#include "app.h"
#include "deck_io.h"
#include <commdlg.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>

static BOOL SetCardDueDate(Flashcard *card, unsigned int intervalDays);
static const char *GetFileNameFromPath(const char *path);
static void ResetListSelectionState(ListSelectionState *selection);

static const char DEFAULT_DECK_DIRECTORY[] = "../decks";
static const char DEFAULT_DECK_FILE_PATH[] = "../decks/java_test.json";

static const int DIAGNOSTIC_PANEL_WIDTH = 300;
static const int DIAGNOSTIC_PANEL_MARGIN = 20;

static const int DIAGNOSTIC_HEADER_HEIGHT = 100;
static const int DIAGNOSTIC_ROW_HEIGHT = 20;
static const int DIAGNOSTIC_BOTTOM_PADDING = 12;
static const int DIAGNOSTIC_VISIBLE_CARD_ROWS = 4;

static const int DIAGNOSTIC_SCROLL_STEP = 20;

static const int LIST_PADDING = 4;
static const int LIST_ROW_HEIGHT = 28;
static const int LIST_ROW_GAP = 4;
static const int LIST_SCROLLBAR_WIDTH = 16;

static const int EDITOR_VALIDATION_PULSE_TICKS = 20;
static const int EDITOR_VALIDATION_TIMER_INTERVAL = 40;

typedef struct EditorLayout
{
    RECT cardList;
    RECT newCard;
    RECT id;
    RECT question;
    RECT answer;
    RECT save;
    RECT delete;
    RECT feedback;
} EditorLayout;

typedef struct DecksLayout
{
    RECT activeDeckPanel;
    RECT panelHeading;
    RECT deckName;
    RECT cardCount;
    RECT dueCount;
    RECT deckFile;
    RECT progressFile;
    RECT openDeckButton;
    
    RECT libraryHeading;
    RECT deckList;
    RECT libraryStatus;
    RECT loadDeckButton;
} DecksLayout;

typedef struct DeckCandidate
{
    Deck deck;
    DeckLoadStatus status;
    
    char deckFilePath[MAX_PATH];
    char progressFilePath[MAX_PATH];
} DeckCandidate;

/* =========================================================
   Private: initialization helpers
   ========================================================= */

static void InitializeFlashcard(
    Flashcard *card,
    const char *id,
    const char *frontText,
    const char *backText
)
{
    card->hits = 0;
    card->misses = 0;
    
    card->streak = 0;
    card->intervalDays = 0;
    
    card->dueDate[0] = '\0';
    
    snprintf(
        card->id,
        sizeof(card->id),
        "%s",
        id
    );
    
    snprintf(
        card->frontText,
        sizeof(card->frontText),
        "%s",
        frontText
    );
    
    snprintf(
        card->backText,
        sizeof(card->backText),
        "%s",
        backText
    );
}

static void InitializeFlashcardView(
    FlashcardView *view
)
{
    SetRect(
        &view->bounds,
        80, 180, 420, 340
    );
    
    view->visibleSide = CARD_FRONT;
    
    view->isPressed = FALSE;
    view->wasDragged = FALSE;
    
    view->dragOffset.x = 0;
    view->dragOffset.y = 0;
    
    view->pressTarget = CARD_PRESS_NONE;
    view->hoverTarget = CARD_HOVER_NONE;
}

static HWND CreateEditorTextField(
    HWND parent,
    int controlId,
    DWORD styles,
    unsigned int textLimit
)
{
    HWND edit = CreateWindowExA(
        WS_EX_CLIENTEDGE,
        "EDIT",
        "",
        WS_CHILD | styles,
        0, 0, 0, 0,
        parent,
        (HMENU)(INT_PTR)controlId,
        GetModuleHandle(NULL),
        NULL
    );
    
    if (edit != NULL)
    {
        SendMessage(
            edit,
            EM_SETLIMITTEXT,
            textLimit,
            0
        );
    }
    
    return edit;
}

static void BeginNewCardDraft(
    EditorView *editor
)
{
    if (editor == NULL)
    {
        return;
    }
    
    ResetListSelectionState(&editor->selection);
    
    if (editor->idEdit == NULL ||
        editor->questionEdit == NULL ||
        editor->answerEdit == NULL)
    {
        return;
    }
    
    SendMessage(
        editor->idEdit,
        EM_SETREADONLY,
        FALSE,
        0
    );
    
    SetWindowTextA(editor->idEdit, "");
    SetWindowTextA(editor->questionEdit, "");
    SetWindowTextA(editor->answerEdit, "");
}

/* =========================================================
   Private: editor validation helpers
   ========================================================= */

static const char *ValidateNewCardId(
    const Deck *deck,
    const char *id
)
{
    if (id[0] == '\0')
    {
        return "Card ID cannot be empty.";
    }
    
    if (strlen(id) >= sizeof(deck->cards[0].id))
    {
        return "Card ID is too long.";
    }
    
    for (size_t i = 0; id[i] != '\0'; i++)
    {
        char c = id[i];
        
        BOOL isValidCharacter =
            (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') ||
            c == '_';
        
        if (!isValidCharacter)
        {
            return "Use only letters, numbers and underscores.";
        }
    }
    
    for (size_t i = 0; i < deck->cardCount; i++)
    {
        if (strcmp(deck->cards[i].id, id) == 0)
        {
            return "Card ID already exists.";
        }
    }
    
    return NULL;
}

static void BeginEditorValidationFeedback(
    EditorView *editor,
    const char *errorMessage
)
{
    editor->validationPassed = errorMessage == NULL;
    
    editor->validationMessage =
        editor->validationPassed
            ? "Card validation passed."
            : errorMessage;
    
    HWND parent = GetParent(editor->idEdit);
    
    if (SetTimer(
            parent,
            EDITOR_VALIDATION_TIMER_ID,
            EDITOR_VALIDATION_TIMER_INTERVAL,
            NULL) != 0)
    {
        editor->validationPulseTicks =
            EDITOR_VALIDATION_PULSE_TICKS;
    }
    else
    {
        editor->validationPulseTicks = 0;
    }
}

static BOOL HasNonWhitespaceText(
    const char *text
)
{
    for (int i = 0; text[i] != '\0'; i++)
    {
        if (isspace((unsigned char)text[i]) == 0)
        {
            return TRUE;
        }
    }
    
    return FALSE;
}

/* =========================================================
   Private: review and session helpers
   ========================================================= */
   
static BOOL IsCardDue(
    const Flashcard *card
)
{
    if (card == NULL)
    {
        return FALSE;
    }
    
    /*
        A card with no due date has never been scheduled
        so make it available for review
    */
    if (card->dueDate[0] == '\0')
    {
        return TRUE;
    }
    
    time_t now = time(NULL);
    
    if (now == (time_t)-1)
    {
        return TRUE;
    }
    
    struct tm *localTime = localtime(&now);
    
    if (localTime == NULL)
    {
        return TRUE;
    }
    
    char today[11];
    
    if (strftime(
            today,
            sizeof(today),
            "%Y-%m-%d",
            localTime
        ) == 0)
    {
        return TRUE;
    }
    
    return strcmp(
        card->dueDate,
        today
    ) <= 0;
}

static size_t CountDueCards(
    const Deck *deck
)
{
    size_t dueCount = 0;
    
    for (size_t i = 0; i < deck->cardCount; i++)
    {
        if (IsCardDue(&deck->cards[i]))
        {
            dueCount++;
        }
    }
    
    return dueCount;
}

static unsigned int GetCardReviewWeight(
    const Flashcard *card
)
{
    if (card->misses <= card->hits)
    {
        return 1;
    }
    
    unsigned int deficit = card->misses - card->hits;
    
    if (deficit > 4)
    {
        deficit = 4;
    }
    
    return 1 + deficit;
}

static void UpdateCardSchedule(
    Flashcard *card,
    CardReviewResult result
)
{
    if (card == NULL)
    {
        return;
    }

    if (result == CARD_REVIEW_MISSED)
    {
        card->streak = 0;
        card->intervalDays = 1;
        
        SetCardDueDate(
            card,
            card->intervalDays
        );

        return;
    }

    if (result != CARD_REVIEW_GOT_IT)
    {
        return;
    }

    card->streak++;

    switch (card->streak)
    {
        case 1:
            card->intervalDays = 1;
            break;

        case 2:
            card->intervalDays = 3;
            break;

        case 3:
            card->intervalDays = 7;
            break;

        default:
            card->intervalDays *= 2;
            break;
    }
    
    SetCardDueDate(
        card,
        card->intervalDays
    );
}

static void BuildDueReviewOrder(
    Deck *deck
)
{
    deck->reviewCount = 0;
    
    for (size_t i = 0; i < deck->cardCount; i++)
    {
        if (IsCardDue(&deck->cards[i]))
        {
            deck->reviewOrder[deck->reviewCount] = i;
            
            deck->reviewCount++;
        }
    }
}

static void BuildFullReviewOrder(
    Deck *deck
)
{
    deck->reviewCount = 0;
    
    for (size_t i =0; i < deck->cardCount; i++)
    {
        deck->reviewOrder[deck->reviewCount] = i;
        
        deck->reviewCount++;
    }
}

// Build a weighted review order without replacement
static void ShuffleReviewOrder(
    Deck *deck
)
{
    if (deck == NULL || deck->cardCount == 0)
    {
        return;
    }
    
    for (size_t position = 0; position < deck->reviewCount; position++)
    {
        unsigned int totalWeight = 0;
        
        for (size_t i = position; i < deck->reviewCount; i++)
        {
            size_t cardIndex = deck->reviewOrder[i];
            
            totalWeight += GetCardReviewWeight(&deck->cards[cardIndex]);
        }
        
        unsigned int roll = (unsigned int)rand() % totalWeight;
        
        size_t selectedPosition = position;
        
        for (size_t i = position; i < deck->reviewCount; i++)
        {
            size_t cardIndex = deck->reviewOrder[i];
            
            unsigned int weight = GetCardReviewWeight(&deck->cards[cardIndex]);
            
            if (roll < weight)
            {
                selectedPosition = i;
                break;
            }
            
            roll -= weight;
        }
        
        size_t temp = deck->reviewOrder[position];
        
        deck->reviewOrder[position] = deck->reviewOrder[selectedPosition];
        
        deck->reviewOrder[selectedPosition] = temp;
    }
    
    deck->reviewPosition = 0;
    
    //deck->currentIndex = deck->reviewOrder[0];
    if (deck->reviewCount > 0)
    {
        deck->currentIndex = deck->reviewOrder[0];
    }
}

static void StartPracticeSession(
    AppState *app
)
{
    app->reviewSessionType = REVIEW_SESSION_PRACTICE;
    
    Deck *deck = &app->deck;
    
    if (deck->cardCount == 0)
    {
        return;
    }
    
    deck->retryCount = 0;
    deck->retryPosition = 0;
    
    BuildFullReviewOrder(deck);
    ShuffleReviewOrder(deck);
    
    if (deck->reviewCount > 0)
    {
        app->reviewMode = REVIEW_MODE_ACTIVE;
    }
}

static void CompactRetryQueue(
    Deck *deck
)
{
    if (deck == NULL || deck->retryPosition == 0)
    {
        return;
    }
    
    size_t pendingCount = deck->retryCount - deck->retryPosition;
    
    for (size_t i = 0; i < pendingCount; i++)
    {
        deck->retryOrder[i] = deck->retryOrder[deck->retryPosition + i];
    }
    
    deck->retryCount = pendingCount;
    
    deck->retryPosition = 0;
}

static void ResetDeckProgress(
    Deck *deck
)
{
    if (deck == NULL)
    {
        return;
    }

    for (size_t i = 0;
         i < deck->cardCount;
         i++)
    {
        deck->cards[i].hits = 0;
        deck->cards[i].misses = 0;
        
        deck->cards[i].streak = 0;
        deck->cards[i].intervalDays = 0;
        
        deck->cards[i].dueDate[0] = '\0';
    }
}

static void RestartReviewSession(
    AppState *app
)
{
    Deck *deck = &app->deck;
    
    if (deck->cardCount == 0)
    {
        return;
    }
    
    app->reviewSessionType = REVIEW_SESSION_SCHEDULED;
    
    deck->retryCount = 0;
    deck->retryPosition = 0;
    
    BuildDueReviewOrder(deck);
    ShuffleReviewOrder(deck);
    
    if (deck->reviewCount > 0)
    {
        app->reviewMode = REVIEW_MODE_ACTIVE;
    }
    else
    {
        app->reviewMode = REVIEW_MODE_NO_CARDS_DUE;
    }
    
    
}

static BOOL SetCardDueDate(
    Flashcard *card,
    unsigned int intervalDays
)
{
    if (card == NULL)
    {
        return FALSE;
    }
    
    time_t now = time(NULL);
    
    if (now == (time_t)-1)
    {
        return FALSE;
    }
    
    struct tm *localTime = localtime(&now);
    
    if (localTime == NULL)
    {
        return FALSE;
    }
    
    struct tm dueTime = *localTime;
    
    dueTime.tm_mday += (int)intervalDays;
    
    dueTime.tm_hour = 0;
    dueTime.tm_min = 0;
    dueTime.tm_sec = 0;
    
    dueTime.tm_isdst = -1;
    
    if (mktime(&dueTime) == (time_t)-1)
    {
        return FALSE;
    }
    
    if (strftime(
            card->dueDate,
            sizeof(card->dueDate),
            "%Y-%m-%d",
            &dueTime
        ) == 0)
    {
        card->dueDate[0] = '\0';
        
        return FALSE;
    }
    
    return TRUE;
}

/* =========================================================
   Private: layout and geometry helpers
   ========================================================= */

static void GetAnswerButtonRects(
    const FlashcardView *view,
    RECT *missedRect,
    RECT *gotItRect
)
{
    int cardWidth = view->bounds.right - view->bounds.left;
    int cardHeight = view->bounds.bottom - view->bounds.top;
    
    int columnLeft = view->bounds.left + (cardWidth * 2 / 3);
    
    int buttonMargin = 16;
    int buttonGap = 14;
    
    int buttonLeft = columnLeft + buttonMargin;
    int buttonRight = view->bounds.right - buttonMargin;
    
    int availableHeight = cardHeight - (buttonMargin * 2);
    int buttonHeight = (availableHeight - buttonGap) / 2;
    
    SetRect(
        missedRect,
        buttonLeft,
        view->bounds.top + buttonMargin,
        buttonRight,
        view->bounds.top + buttonMargin + buttonHeight
    );
    
    SetRect(
        gotItRect,
        buttonLeft,
        view->bounds.top + buttonMargin + buttonHeight + buttonGap,
        buttonRight,
        view->bounds.bottom - buttonMargin
    );
}

static void GetReviewAgainButtonRect(
    const RECT *clientRect,
    RECT *buttonRect
)
{
    int buttonWidth = 160;
    int buttonHeight = 40;
    
    int centerX =
        (clientRect->left + clientRect->right) / 2;
    
    int centerY =
        (clientRect->top + clientRect->bottom) / 2;
    
    SetRect(
        buttonRect,
        centerX - buttonWidth / 2, centerY + 30,
        centerX + buttonWidth / 2, centerY + 30 + buttonHeight
    );
}

static void GetResetProgressButtonRect(
    const RECT *clientRect,
    RECT *buttonRect
)
{
    int buttonWidth = 160;
    int buttonHeight = 40;

    int centerX =
        (clientRect->left + clientRect->right) / 2;

    int centerY =
        (clientRect->top + clientRect->bottom) / 2;

    SetRect(
        buttonRect,
        centerX - buttonWidth / 2,
        centerY + 85,
        centerX + buttonWidth / 2,
        centerY + 85 + buttonHeight
    );
}

static int GetDiagnosticsContentHeight(
    const Deck *deck
)
{
    return
        DIAGNOSTIC_HEADER_HEIGHT +
        ((int)deck->cardCount * DIAGNOSTIC_ROW_HEIGHT) +
        DIAGNOSTIC_BOTTOM_PADDING;
}

static void GetDiagnosticsRect(
    const RECT *clientRect,
    const Deck *deck,
    RECT *panelRect
)
{    
    int contentHeight = GetDiagnosticsContentHeight(deck);
    
    int defaultPanelHeight = 
        DIAGNOSTIC_HEADER_HEIGHT +
        (DIAGNOSTIC_VISIBLE_CARD_ROWS * DIAGNOSTIC_ROW_HEIGHT) +
        DIAGNOSTIC_BOTTOM_PADDING;
    
    int maxPanelHeight =
        clientRect->bottom -
        (DIAGNOSTIC_PANEL_MARGIN * 2);
    
    if (maxPanelHeight < 1)
    {
        maxPanelHeight = 1;
    }
    
    int panelHeight = contentHeight;
    
    if (panelHeight > defaultPanelHeight)
    {
        panelHeight = defaultPanelHeight;
    }
    
    if (panelHeight > maxPanelHeight)
    {
        panelHeight = maxPanelHeight;
    }
    
    SetRect(
        panelRect,
        clientRect->right - 
            DIAGNOSTIC_PANEL_WIDTH - 
            DIAGNOSTIC_PANEL_MARGIN,
        DIAGNOSTIC_PANEL_MARGIN,
        clientRect->right - DIAGNOSTIC_PANEL_MARGIN,
        DIAGNOSTIC_PANEL_MARGIN + panelHeight
    );
}

static void GetModeTabRects(
    RECT *reviewRect,
    RECT *deckRect,
    RECT *editorRect
)
{
    const int left = 20;
    const int top = 20;
    const int width = 100;
    const int height = 30;
    const int gap = 8;
    
    SetRect(
        reviewRect,
        left,
        top,
        left + width,
        top + height
    );
    
    SetRect(
        deckRect,
        reviewRect->right + gap,
        top,
        reviewRect->right + gap + width,
        top + height
    );
    
    SetRect(
        editorRect,
        deckRect->right + gap,
        top,
        deckRect->right + gap + width,
        top + height
    );
}

static BOOL GetDecksLayoutRects(
    const RECT *clientRect,
    DecksLayout *layout
)
{
    const int margin = 20;
    const int contentTop = 90;
    const int panelHeight = 184;
    const int panelPadding = 12;
    const int rowHeight = 24;
    const int gap = 20;
    
    const int buttonWidth = 160;
    const int buttonHeight = 34;
    
    const int libraryWidth = 240;
    const int headingHeight = 24;
    const int statusHeight = 24;
    const int statusGap = 10;
    
    int contentRight = clientRect->right - margin;
    int libraryRight = margin + libraryWidth;
    int detailLeft = libraryRight + gap;
    int panelTop = contentTop + headingHeight;
    
    if (contentRight - detailLeft <
            buttonWidth * 2 + gap ||
        clientRect->bottom <
            panelTop + panelHeight + gap +
            buttonHeight + margin)
    {
        return FALSE;
    }
    
    SetRect(
        &layout->activeDeckPanel,
        detailLeft,
        panelTop,
        contentRight,
        panelTop + panelHeight
    );
    
    SetRect(
        &layout->panelHeading,
        layout->activeDeckPanel.left + panelPadding,
        layout->activeDeckPanel.top + panelPadding,
        layout->activeDeckPanel.right - panelPadding,
        layout->activeDeckPanel.top + panelPadding +
            rowHeight
    );
    
    SetRect(
        &layout->deckName,
        layout->activeDeckPanel.left + panelPadding,
        layout->panelHeading.bottom,
        layout->activeDeckPanel.right - panelPadding,
        layout->panelHeading.bottom + rowHeight
    );
    
    SetRect(
        &layout->cardCount,
        layout->activeDeckPanel.left + panelPadding,
        layout->deckName.bottom,
        layout->activeDeckPanel.right - panelPadding,
        layout->deckName.bottom + rowHeight
    );
    
    SetRect(
        &layout->dueCount,
        layout->activeDeckPanel.left + panelPadding,
        layout->cardCount.bottom,
        layout->activeDeckPanel.right - panelPadding,
        layout->cardCount.bottom + rowHeight
    );
    
    SetRect(
        &layout->deckFile,
        layout->activeDeckPanel.left + panelPadding,
        layout->dueCount.bottom,
        layout->activeDeckPanel.right - panelPadding,
        layout->dueCount.bottom + rowHeight
    );
    
    SetRect(
        &layout->progressFile,
        layout->activeDeckPanel.left + panelPadding,
        layout->deckFile.bottom,
        layout->activeDeckPanel.right - panelPadding,
        layout->deckFile.bottom + rowHeight
    );
    
    
    
    SetRect(
        &layout->libraryHeading,
        margin,
        contentTop,
        libraryRight,
        panelTop
    );
    
    SetRect(
        &layout->deckList,
        margin,
        panelTop,
        libraryRight,
        clientRect->bottom - (margin + statusHeight + statusGap)
    );
    
    SetRect(
        &layout->libraryStatus,
        margin,
        layout->deckList.bottom + statusGap,
        libraryRight,
        clientRect->bottom - margin
    );
    
    SetRect(
        &layout->loadDeckButton,
        detailLeft,
        layout->activeDeckPanel.bottom + gap,
        detailLeft + buttonWidth,
        layout->activeDeckPanel.bottom + gap + buttonHeight
    );
    
    SetRect(
        &layout->openDeckButton,
        layout->loadDeckButton.right + gap,
        layout->loadDeckButton.top,
        layout->loadDeckButton.right + gap + buttonWidth,
        layout->loadDeckButton.bottom
    );
    
    return TRUE;
}

static void GetEditorLayoutRects(
    const RECT *clientRect,
    EditorLayout *layout
)
{
    const int margin = 20;
    const int contentTop = 90;
    const int gap = 20;
    
    const int cardListWidth = 200;
    
    const int buttonWidth = 100;
    const int buttonHeight = 34;
    
    int contentRight = clientRect->right - margin;
    
    SetRect(
        &layout->cardList,
        margin,
        contentTop + 24,
        margin + cardListWidth,
        clientRect->bottom - 80
    );
    
    SetRect(
        &layout->newCard,
        layout->cardList.left,
        layout->cardList.bottom + 10,
        layout->cardList.right,
        layout->cardList.bottom + 10 + buttonHeight
    );
    
    int editorLeft = layout->cardList.right + gap;
    
    SetRect(
        &layout->id,
        editorLeft,
        contentTop + 24,
        contentRight,
        contentTop + 52
    );
    
    SetRect(
        &layout->question,
        editorLeft,
        layout->id.bottom + 32,
        contentRight,
        layout->id.bottom + 102
    );
    
    SetRect(
        &layout->answer,
        editorLeft,
        layout->question.bottom + 32,
        contentRight,
        layout->question.bottom + 132
    );
    
    SetRect(
        &layout->delete,
        contentRight - buttonWidth,
        layout->answer.bottom + 20,
        contentRight,
        layout->answer.bottom + 20 + buttonHeight
    );
    
    SetRect(
        &layout->save,
        layout->delete.left - gap - buttonWidth,
        layout->delete.top,
        layout->delete.left - gap,
        layout->delete.bottom
    );
    
    SetRect(
        &layout->feedback,
        editorLeft,
        layout->save.top,
        layout->save.left - 10,
        layout->save.bottom
    );
}

static BOOL GetListRowRect(
    const RECT *listRect,
    size_t rowIndex,
    RECT *rowRect
)
{
    int rowTop = listRect->top + LIST_PADDING +
                 (int)rowIndex * 
                 (LIST_ROW_HEIGHT + LIST_ROW_GAP);
    
    SetRect(
        rowRect,
        listRect->left + LIST_PADDING,
        rowTop,
        listRect->right - 
            LIST_PADDING -
            LIST_SCROLLBAR_WIDTH,
        rowTop + LIST_ROW_HEIGHT
    );
    
    return
        rowRect->bottom <= listRect->bottom - LIST_PADDING &&
        rowRect->right > rowRect->left;
}

static BOOL GetListHitIndex(
    const RECT *listRect,
    size_t itemCount,
    const ListScrollState *scroll,
    POINT mousePosition,
    size_t *hitIndex
)
{
    if (!PtInRect(listRect, mousePosition))
    {
        return FALSE;
    }
    
    for (size_t i = (size_t)scroll->firstVisibleRow;
         i < itemCount;
         i++)
    {
        RECT rowRect;
        
        size_t rowIndex =
            i - (size_t)scroll->firstVisibleRow;
        
        if (!GetListRowRect(
                listRect,
                rowIndex,
                &rowRect))
        {
            break;
        }
        
        if (PtInRect(&rowRect, mousePosition))
        {
            *hitIndex = i;
            
            return TRUE;
        }
    }
    
    return FALSE;
}

static void GetMainContentRect(
    const RECT *clientRect,
    RECT *contentRect
)
{
    const int sideMargin = 20;
    const int contentTop = 135;
    const int bottomMargin = 20;
    
    SetRect(
        contentRect,
        sideMargin,
        contentTop,
        clientRect->right - sideMargin,
        clientRect->bottom - bottomMargin
    );
}

static void ResetListScrollState(
    ListScrollState *scroll
)
{
    *scroll = (ListScrollState){0};
}

static int GetListVisibleRowCount(
    const RECT *listRect
)
{
    int availableHeight =
        listRect->bottom -
        listRect->top -
        LIST_PADDING * 2;
    
    if (availableHeight < LIST_ROW_HEIGHT)
    {
        return 0;
    }
    
    return
        (availableHeight + LIST_ROW_GAP) /
        (LIST_ROW_HEIGHT + LIST_ROW_GAP);
}

static int GetListMaxScrollRow(
    const RECT *listRect,
    size_t itemCount
)
{
    int visibleCount = GetListVisibleRowCount(listRect);
    
    int maxScrollRow = (int)itemCount - visibleCount;
    
    return maxScrollRow > 0
        ? maxScrollRow
        : 0;
}

static int ClampListScrollRow(
    int row,
    int maxScrollRow
)
{
    if (row < 0)
    {
        return 0;
    }
    
    if (row > maxScrollRow)
    {
        return maxScrollRow;
    }
    
    return row;
}

static void ClampListScrollState(
    const RECT *listRect,
    size_t itemCount,
    ListScrollState *scroll
)
{
    int maxScrollRow =
        GetListMaxScrollRow(
            listRect,
            itemCount
        );
    
    scroll->firstVisibleRow =
        ClampListScrollRow(
            scroll->firstVisibleRow,
            maxScrollRow
        );
}

static BOOL UpdateListWheelScroll(
    const RECT *listRect,
    size_t itemCount,
    int wheelDelta,
    ListScrollState *scroll
)
{
    int previousRow = scroll->firstVisibleRow;
    
    if (wheelDelta > 0)
    {
        (scroll->firstVisibleRow)--;
    }
    else if (wheelDelta < 0)
    {
        (scroll->firstVisibleRow)++;
    }
    
    ClampListScrollState(
        listRect,
        itemCount,
        scroll
    );
    
    return scroll->firstVisibleRow != previousRow;
}

static BOOL GetListScrollbarRects(
    const RECT *listRect,
    size_t itemCount,
    int firstVisibleRow,
    RECT *trackRect,
    RECT *thumbRect
)
{
    int visibleCount = GetListVisibleRowCount(listRect);
    
    int maxScrollRow = GetListMaxScrollRow(listRect, itemCount);
    
    if (visibleCount == 0 || maxScrollRow == 0)
    {
        return FALSE;
    }
    
    SetRect(
        trackRect,
        listRect->right - LIST_SCROLLBAR_WIDTH,
        listRect->top + LIST_PADDING,
        listRect->right - LIST_PADDING,
        listRect->bottom - LIST_PADDING
    );
    
    int trackHeight = trackRect->bottom - trackRect->top;
    
    int thumbHeight = trackHeight * visibleCount / (int)itemCount;
    
    if (thumbHeight < 12)
    {
        thumbHeight = 12;
    }
    
    int availableTravel = trackHeight - thumbHeight;
    
    int thumbOffset = availableTravel *
        ClampListScrollRow(firstVisibleRow, maxScrollRow) /
        maxScrollRow;
    
    SetRect(
        thumbRect,
        trackRect->left,
        trackRect->top + thumbOffset,
        trackRect->right,
        trackRect->top + thumbOffset + thumbHeight
    );
    
    return TRUE;
}

static BOOL BeginListScrollbarDrag(
    const RECT *listRect,
    size_t itemCount,
    POINT mousePosition,
    ListScrollState *scroll
)
{
    RECT trackRect;
    RECT thumbRect;
    
    if (!GetListScrollbarRects(
            listRect,
            itemCount,
            scroll->firstVisibleRow,
            &trackRect,
            &thumbRect))
    {
        return FALSE;
    }
    
    if (!PtInRect(&thumbRect, mousePosition))
    {
        return FALSE;
    }
    
    scroll->isScrollbarDragging = TRUE;
    
    scroll->scrollbarDragOffset = mousePosition.y - thumbRect.top;
    
    return TRUE;
}

static BOOL UpdateListScrollbarDrag(
    const RECT *listRect,
    size_t itemCount,
    int mouseY,
    ListScrollState *scroll
)
{
    RECT trackRect;
    RECT thumbRect;
    
    if (!GetListScrollbarRects(
            listRect,
            itemCount,
            scroll->firstVisibleRow,
            &trackRect,
            &thumbRect))
    {
        return FALSE;
    }
    
    int availableTravel =
        (trackRect.bottom - trackRect.top) -
        (thumbRect.bottom - thumbRect.top);
    
    int maxScrollRow =
        GetListMaxScrollRow(listRect, itemCount);
    
    if (availableTravel <= 0 || maxScrollRow <= 0)
    {
        return FALSE;
    }
    
    int desiredOffset =
        ClampListScrollRow(
            mouseY - scroll->scrollbarDragOffset - trackRect.top,
            availableTravel
        );
    
    int newRow =
        (desiredOffset * maxScrollRow +
         availableTravel / 2) /
        availableTravel;
    
    if (newRow == scroll->firstVisibleRow)
    {
        return FALSE;
    }
    
    scroll->firstVisibleRow = newRow;
    
    return TRUE;
}

static void ResetListSelectionState(
    ListSelectionState *selection
)
{
    *selection = (ListSelectionState){0};
}

static BOOL IsListIndexSelected(
    const ListSelectionState *selection,
    size_t index
)
{
    return selection->hasSelection &&
           selection->selectedIndex == index;
}

static BOOL HasValidListSelection(
    const ListSelectionState *selection,
    size_t itemCount
)
{
    return selection->hasSelection &&
           selection->selectedIndex < itemCount;
}

static BOOL UpdateListSelection(
    ListSelectionState *selection,
    size_t itemCount,
    size_t index
)
{
    if (index >= itemCount)
    {
        return FALSE;
    }
    
    if (IsListIndexSelected(selection, index))
    {
        return FALSE;
    }
    
    selection->hasSelection = TRUE;
    selection->selectedIndex = index;
    
    return TRUE;
}

/* =========================================================
   Private: drawing helpers
   ========================================================= */

static void DrawCardBackground(
    HDC hdc,
    const FlashcardView *view
)
{
    COLORREF cardColor;
    
    if (view->visibleSide == CARD_FRONT)
    {
        /* subtle cool blue-gray */
        if (view->pressTarget == CARD_PRESS_SURFACE)
        {
            cardColor = RGB(210, 220, 228);
        }
        else if (view->hoverTarget == CARD_HOVER_SURFACE)
        {
            cardColor = RGB(220, 230, 238);
        }
        else
        {
            cardColor = RGB(235, 242, 248);
        }
    }
    else
    {
        /* subtle warm green-gray */
        if (view->pressTarget == CARD_PRESS_SURFACE)
        {
            cardColor = RGB(216, 222, 207);
        }
        else if (view->hoverTarget == CARD_HOVER_SURFACE)
        {
            cardColor = RGB(228, 233, 219);
        }
        else
        {
            cardColor = RGB(240, 244, 232);
        }
    }
    
    HBRUSH cardBrush = CreateSolidBrush(cardColor);
    
    if (cardBrush == NULL)
    {
        return;
    }
    
    HBRUSH oldBrush = (HBRUSH)SelectObject(hdc, cardBrush);
    
    HPEN oldPen = 
        (HPEN)SelectObject(hdc, GetStockObject(BLACK_PEN));
    
    Rectangle(
        hdc,
        view->bounds.left,
        view->bounds.top,
        view->bounds.right,
        view->bounds.bottom
    );
    
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    
    DeleteObject(cardBrush);
}

static void DrawCardText(
    HDC hdc,
    const Flashcard *card,
    const FlashcardView *view
)
{
    const char *cardText =
        view->visibleSide == CARD_FRONT
            ? card->frontText
            : card->backText;
    
    RECT contentRect = view->bounds;
    
    contentRect.left += 24;
    contentRect.top += 24;
    
    /*
        Leave extra room underneath for:
            - reveal hint on the front
            - grading buttons on the back
    */
    
    if (view->visibleSide == CARD_FRONT)
    {
        contentRect.right -= 24;
        
        // Reserve lower area for reveal hint
        
        contentRect.bottom -= 70;
    }
    else
    {
        int cardWidth = view->bounds.right - view->bounds.left;
        
        // Stop answer text before right-hand button column
        
        contentRect.right =
            view->bounds.left + (cardWidth * 2 / 3) - 16;
        
        contentRect.bottom -= 24;
    }
    
    RECT measuredRect = contentRect;
    
    DrawText(
        hdc,
        cardText,
        -1,
        &measuredRect,
        DT_CENTER | DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX
    );
    
    int textHeight =
        measuredRect.bottom - measuredRect.top;
    
    int availableHeight =
        contentRect.bottom - contentRect.top;
    
    if (textHeight < availableHeight)
    {
        contentRect.top +=
            (availableHeight - textHeight) / 2;
    }
    
    int oldBackgroundMode = SetBkMode(hdc, TRANSPARENT);
    
    DrawText(
        hdc,
        cardText,
        -1,
        &contentRect,
        DT_CENTER | DT_WORDBREAK | DT_NOPREFIX
    );
    
    SetBkMode(
        hdc, oldBackgroundMode
    );
}

static void DrawRevealHint(
    HDC hdc,
    const FlashcardView *view
)
{
    RECT hintRect = view->bounds;
    
    hintRect.left += 20;
    hintRect.right -= 20;
    
    hintRect.bottom -= 12;
    hintRect.top = hintRect.bottom - 24;
    
    COLORREF oldTextColor =
        SetTextColor(
            hdc,
            RGB(110, 110, 110)
        );
    
    int oldBackgroundMode =
        SetBkMode(
            hdc, TRANSPARENT
        );
    
    DrawText(
        hdc,
        "Click to reveal",
        -1,
        &hintRect,
        DT_RIGHT | DT_SINGLELINE
    );
    
    SetBkMode(
        hdc,
        oldBackgroundMode
    );
    
    SetTextColor(
        hdc,
        oldTextColor
    );
}

static void DrawAnswerControls(
    HDC hdc,
    const FlashcardView *view
)
{
    RECT missedRect;
    RECT gotItRect;
    
    GetAnswerButtonRects(
        view,
        &missedRect,
        &gotItRect
    );
    
    COLORREF missedColor;
    COLORREF gotItColor;
    
    if (view->pressTarget == CARD_PRESS_MISSED)
    {
        missedColor = RGB(155, 65, 65);
    }
    else if (view->hoverTarget == CARD_HOVER_MISSED)
    {
        missedColor = RGB(170, 75, 75);
    }
    else
    {
        missedColor = RGB(185, 85, 85);
    }
    
    if (view->pressTarget == CARD_PRESS_GOT_IT)
    {
        gotItColor = RGB(50, 100, 60);
    }
    else if (view->hoverTarget == CARD_HOVER_GOT_IT)
    {
        gotItColor = RGB(60, 112, 70);
    }
    else
    {
        gotItColor = RGB(70, 125, 80);
    }
    
    HBRUSH missedBrush = CreateSolidBrush(missedColor);
    HBRUSH gotItBrush = CreateSolidBrush(gotItColor);
    
    if (missedBrush == NULL || gotItBrush == NULL)
    {
        if (missedBrush != NULL)
        {
            DeleteObject(missedBrush);
        }
        
        if (gotItBrush != NULL)
        {
            DeleteObject(gotItBrush);
        }
        
        return;
    }
    
    HPEN oldPen =
        (HPEN)SelectObject(
            hdc,
            GetStockObject(BLACK_PEN)
        );
    
    HBRUSH oldBrush =
        (HBRUSH)SelectObject(
            hdc,
            missedBrush
        );
    
    Rectangle(
        hdc,
        missedRect.left,
        missedRect.top,
        missedRect.right,
        missedRect.bottom
    );
    
    SelectObject(hdc, gotItBrush);
    
    Rectangle(
        hdc,
        gotItRect.left,
        gotItRect.top,
        gotItRect.right,
        gotItRect.bottom
    );
    
    COLORREF oldTextColor = 
        SetTextColor(
            hdc,
            RGB(255, 255, 255)
        );
    
    int oldBackgroundMode =
        SetBkMode(
            hdc,
            TRANSPARENT
        );
    
    DrawText(
        hdc,
        "Missed",
        -1,
        &missedRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "Got It",
        -1,
        &gotItRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    SetBkMode(
        hdc,
        oldBackgroundMode
    );
    
    SetTextColor(
        hdc,
        oldTextColor
    );
    
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    
    DeleteObject(missedBrush);
    DeleteObject(gotItBrush);
}

static void DrawDiagnosticsScrollIndicator(
    HDC hdc,
    const RECT *panelRect,
    const Deck *deck,
    int scrollOffset
)
{
    int contentHeight = GetDiagnosticsContentHeight(deck);
    
    int panelHeight = panelRect->bottom - panelRect->top;
    
    int maxScrollOffset = contentHeight - panelHeight;
    
    if (maxScrollOffset <= 0)
    {
        return;
    }
    
    int dotSize = 6;
    int margin = 8;
    
    int travelTop = panelRect->top + margin;
    
    int travelBottom = panelRect->bottom - margin - dotSize;
    
    int travelDistance = travelBottom - travelTop;
    
    if (travelDistance <= 0)
    {
        return;
    }
    
    int dotTop = travelTop + (scrollOffset * travelDistance) / maxScrollOffset;
    
    HBRUSH oldBrush = (HBRUSH)SelectObject(
                        hdc,
                        GetStockObject(DKGRAY_BRUSH)
                      );
    
    HPEN oldPen = (HPEN)SelectObject(
                    hdc,
                    GetStockObject(NULL_PEN)
                  );
    
    int dotLeft = panelRect->right - margin - dotSize;
    
    Ellipse(
        hdc,
        dotLeft, dotTop,
        dotLeft + dotSize,
        dotTop + dotSize
    );
    
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
}

static void DrawStatusDot(
    HDC hdc,
    int x,
    int y,
    BOOL success
)
{
    COLORREF dotColor =
        success
            ? RGB(70, 140, 80)
            : RGB(180, 70, 70);
    
    HBRUSH brush = CreateSolidBrush(dotColor);
    
    if (brush == NULL)
    {
        return;
    }
    
    HBRUSH oldBrush =
        (HBRUSH)SelectObject(
            hdc, brush
        );
    
    Ellipse(
        hdc, x, y,
        x + 10, y + 10
    );
    
    SelectObject(
        hdc,
        oldBrush
    );
    
    DeleteObject(brush);
}

static void DrawStatusRow(
    HDC hdc, int x, int y,
    BOOL success, const char *label
)
{
    DrawStatusDot(hdc, x, y, success);
    TextOut(hdc, x + 18, y - 3, label, (int)strlen(label));
}

static BOOL AppendDiagnosticText(
    char *buffer,
    size_t bufferSize,
    size_t *used,
    const char *format,
    ...
)
{
    if (buffer == NULL || used == NULL ||
        format == NULL || bufferSize == 0 ||
        *used >= bufferSize - 1)
    {
        return FALSE;
    }
    
    size_t remaining = bufferSize - *used;
    
    va_list arguments;
    
    va_start(arguments, format);
    
    int written = vsnprintf(
        buffer + *used,
        remaining,
        format,
        arguments
    );
    
    va_end(arguments);
    
    if (written < 0)
    {
        buffer[*used] = '\0';
        return FALSE;
    }
    
    if ((size_t)written >= remaining)
    {
        *used = bufferSize - 1;
        buffer[*used] = '\0';
        
        return FALSE;
    }
    
    *used += (size_t)written;
    
    return TRUE;
}

static void DrawModeTab(
    HDC hdc,
    const RECT *rect,
    const char *label,
    BOOL isActive
)
{
    if (hdc == NULL ||
        rect == NULL ||
        label == NULL)
    {
        return;
    }
    
    HBRUSH tabBrush =
        CreateSolidBrush(
            isActive
                ? RGB(210, 215, 225)
                : RGB(235, 235, 235)
        );
    
    if (tabBrush == NULL)
    {
        return;
    }
    
    HBRUSH oldBrush =
        (HBRUSH)SelectObject(
            hdc,
            tabBrush
        );
    
    HPEN oldPen =
        (HPEN)SelectObject(
            hdc,
            GetStockObject(BLACK_PEN)
        );
    
    Rectangle(
        hdc,
        rect->left,
        rect->top,
        rect->right,
        rect->bottom
    );
    
    RECT textRect = *rect;
    
    int oldBackgroundMode =
        SetBkMode(
            hdc,
            TRANSPARENT
        );
    
    DrawText(
        hdc,
        label,
        -1,
        &textRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    SetBkMode(
        hdc,
        oldBackgroundMode
    );
    
    SelectObject(
        hdc,
        oldPen
    );
    
    SelectObject(
        hdc,
        oldBrush
    );
    
    DeleteObject(
        tabBrush
    );
}

static void DrawListRow(
    HDC hdc,
    const RECT *rowRect,
    const char *text,
    BOOL isSelected
)
{
    FillRect(
        hdc,
        rowRect,
        GetSysColorBrush(
            isSelected
                ? COLOR_HIGHLIGHT
                : COLOR_WINDOW
        )
    );
    
    FrameRect(
        hdc,
        rowRect,
        GetSysColorBrush(COLOR_WINDOWFRAME)
    );
    
    COLORREF oldTextColor =
        SetTextColor(
            hdc,
            GetSysColor(
                isSelected
                    ? COLOR_HIGHLIGHTTEXT
                    : COLOR_WINDOWTEXT
            )
        );
    
    RECT textRect = *rowRect;
    
    InflateRect(&textRect, -6, 0);
    
    DrawTextA(
        hdc,
        text,
        -1,
        &textRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE |
        DT_END_ELLIPSIS | DT_NOPREFIX
    );
    
    SetTextColor(hdc, oldTextColor);
}

static void DrawDeckLibraryList(
    HDC hdc,
    const RECT *listRect,
    const DeckLibrary *library,
    const char *activeDeckPath
)
{
    if (!library->scanSucceeded)
    {
        return;
    }
    
    int oldBackgroundMode = SetBkMode(hdc, TRANSPARENT);
    
    for (size_t i = (size_t)library->scroll.firstVisibleRow;
         i < library->deckCount;
         i++)
    {
        RECT rowRect;
        
        size_t rowIndex = i - (size_t)library->scroll.firstVisibleRow;
        
        if (!GetListRowRect(
                listRect,
                rowIndex,
                &rowRect))
        {
            break;
        }
        
        BOOL isSelected =
            IsListIndexSelected(&library->selection, i);
        
        BOOL isActive =
            activeDeckPath != NULL &&
            activeDeckPath[0] != '\0' &&
            _stricmp(
                library->filePaths[i],
                activeDeckPath
            ) == 0;
        
        char displayName[MAX_PATH + 16];
        
        snprintf(
            displayName,
            sizeof(displayName),
            "%s%s",
            isActive
                ? "[Active] "
                : "",
            GetFileNameFromPath(library->filePaths[i])
        );
        
        DrawListRow(
            hdc,
            &rowRect,
            displayName,
            isSelected
        );
    }
    
    SetBkMode(hdc, oldBackgroundMode);
}

static void DrawEditorCardList(
    HDC hdc,
    const RECT *listRect,
    const Deck *deck,
    const EditorView *editor
)
{
    if (listRect == NULL ||
        deck == NULL)
    {
        return;
    }
    
    int oldBackgroundMode = SetBkMode(hdc, TRANSPARENT);
    
    for (size_t i = (size_t)editor->scroll.firstVisibleRow; i < deck->cardCount; i++)
    {
        RECT rowRect;
        
        size_t rowIndex = i - (size_t)editor->scroll.firstVisibleRow;
        
        if (!GetListRowRect(
                listRect,
                rowIndex,
                &rowRect))
        {
            break;
        }
        
        BOOL isSelected =
            IsListIndexSelected(&editor->selection, i);
        
        DrawListRow(
            hdc,
            &rowRect,
            deck->cards[i].frontText,
            isSelected
        );
    }
    
    SetBkMode(hdc, oldBackgroundMode);
}

static void DrawListScrollbar(
    HDC hdc,
    const RECT *listRect,
    size_t itemCount,
    int firstVisibleRow
)
{
    RECT trackRect;
    RECT thumbRect;
    
    if (!GetListScrollbarRects(
            listRect,
            itemCount,
            firstVisibleRow,
            &trackRect,
            &thumbRect))
    {
        return;
    }
    
    FillRect(
        hdc,
        &trackRect,
        GetSysColorBrush(COLOR_3DFACE)
    );
    
    FillRect(
        hdc,
        &thumbRect,
        GetSysColorBrush(COLOR_3DSHADOW)
    );
}

static void DrawEditorSaveBackground(
    HDC hdc,
    const RECT *saveRect,
    const EditorView *editor
)
{
    COLORREF normalColor = GetSysColor(COLOR_WINDOW);
    
    COLORREF feedbackColor =
        editor->validationPassed
            ? RGB(145, 200, 155)
            : RGB(210, 125, 125);
    
    double intensity =
        (double)editor->validationPulseTicks /
        EDITOR_VALIDATION_PULSE_TICKS;
    
    int red =
        GetRValue(normalColor) +
        (int)((GetRValue(feedbackColor) -
               GetRValue(normalColor)) * intensity);
    
    int green =
        GetGValue(normalColor) +
        (int)((GetGValue(feedbackColor) -
               GetGValue(normalColor)) * intensity);
    
    int blue =
        GetBValue(normalColor) +
        (int)((GetBValue(feedbackColor) -
               GetBValue(normalColor)) * intensity);
    
    HBRUSH brush = CreateSolidBrush(
        RGB(red, green, blue)
    );
    
    if (brush != NULL)
    {
        FillRect(hdc, saveRect, brush);
        DeleteObject(brush);
    }
    else
    {
        FillRect(
            hdc,
            saveRect,
            GetSysColorBrush(COLOR_WINDOW)
        );
    }
    
    FrameRect(
        hdc,
        saveRect,
        GetSysColorBrush(COLOR_WINDOWFRAME)
    );
}

/* =========================================================
   Private: deck loading
   ========================================================= */

// Assumed the caller supplies a valid, null-terminated string
static const char *GetFileNameFromPath(
    const char *path
)
{
    const char *fileName = path;
    
    for (const char *cursor = path;
        *cursor != '\0';
        cursor++)
    {
        if (*cursor == '\\' || *cursor == '/')
        {
            fileName = cursor + 1;
        }
    }
    
    return fileName;
}

static BOOL BuildProgressFilePath(
    const char *deckFilePath,
    char *progressFilePath,
    size_t progressFilePathSize
)
{
    const char extension[] = ".json";
    const char progressSuffix[] = "_progress.json";

    size_t pathLength = strlen(deckFilePath);
    size_t extensionLength = sizeof(extension) - 1;
    size_t suffixLength = sizeof(progressSuffix) - 1;

    // Require a JSON file extension
    if (pathLength <= extensionLength ||
        _stricmp(
            deckFilePath + pathLength - extensionLength,
            extension
        ) != 0)
    {
        return FALSE;
    }

    // Prevent progress files from being loaded as decks
    if (pathLength >= suffixLength &&
        _stricmp(
            deckFilePath + pathLength - suffixLength,
            progressSuffix
        ) == 0)
    {
        return FALSE;
    }

    size_t stemLength = pathLength - extensionLength;

    // Ensure the complete progress path fits
    if (stemLength >= progressFilePathSize ||
        sizeof(progressSuffix) >
            progressFilePathSize - stemLength)
    {
        return FALSE;
    }

    // Copy original path without its extension
    memcpy(
        progressFilePath,
        deckFilePath,
        stemLength
    );

    // Append progress suffix and null terminator
    memcpy(
        progressFilePath + stemLength,
        progressSuffix,
        sizeof(progressSuffix)
    );

    return TRUE;
}

static int CompareDeckPaths(
    const void *left,
    const void *right
)
{
    const char *leftPath = left;
    const char *rightPath = right;
    
    return _stricmp(
        GetFileNameFromPath(leftPath),
        GetFileNameFromPath(rightPath)
    );
}

static BOOL HasValidDeckSelection(
    const DeckLibrary *library
)
{
    return library->scanSucceeded &&
        HasValidListSelection(&library->selection,
                                library->deckCount);
}

static void RefreshDeckLibrary(
    DeckLibrary *library
)
{
    library->deckCount = 0;
    library->scanSucceeded = FALSE;
    library->incomplete = FALSE;
    
    ResetListSelectionState(&library->selection);
    
    library->previewStatus = (DeckLoadStatus){0};
    library->previewProgressFilePath[0] = '\0';
    library->previewDueCount = 0;
    
    ResetListScrollState(&library->scroll);
    
    char directory[MAX_PATH];
    
    DWORD directoryLength = GetFullPathNameA(
        DEFAULT_DECK_DIRECTORY,
        sizeof(directory),
        directory,
        NULL
    );
    
    if (directoryLength == 0 ||
        directoryLength >= sizeof(directory))
    {
        return;
    }
    
    char searchPattern[MAX_PATH];
    
    int length = snprintf(
        searchPattern,
        sizeof(searchPattern),
        "%s\\*.json",
        directory
    );
    
    if (length < 0 ||
        (size_t)length >= sizeof(searchPattern))
    {
        return;
    }
    
    WIN32_FIND_DATAA fileData;
    
    HANDLE searchHandle = FindFirstFileA(
        searchPattern,
        &fileData
    );
    
    if (searchHandle == INVALID_HANDLE_VALUE)
    {
        library->scanSucceeded =
            GetLastError() == ERROR_FILE_NOT_FOUND;
        
        return;
    }
    
    do
    {
        if (fileData.dwFileAttributes &
            FILE_ATTRIBUTE_DIRECTORY)
        {
            continue;
        }
        
        char candidatePath[MAX_PATH];
        
        length = snprintf(
            candidatePath,
            sizeof(candidatePath),
            "%s\\%s",
            directory,
            fileData.cFileName
        );
        
        if (length < 0 ||
            (size_t)length >= sizeof(candidatePath))
        {
            library->incomplete = TRUE;
            continue;
        }
        
        char progressPath[MAX_PATH];
        
        if (!BuildProgressFilePath(
                candidatePath,
                progressPath,
                sizeof(progressPath)))
        {
            continue;
        }
        
        if (library->deckCount >= MAX_LIBRARY_DECKS)
        {
            library->incomplete = TRUE;
            continue;
        }
        
        strcpy(
            library->filePaths[library->deckCount],
            candidatePath
        );
        
        library->deckCount++;
        
    } while (FindNextFileA(searchHandle, &fileData));
    
    DWORD searchError = GetLastError();
    
    FindClose(searchHandle);
    
    if (searchError != ERROR_NO_MORE_FILES)
    {
        library->deckCount = 0;
        return;
    }
    
    qsort(
        library->filePaths,
        library->deckCount,
        sizeof(library->filePaths[0]),
        CompareDeckPaths
    );
    
    library->scanSucceeded = TRUE;
}

static void ResetDeckViewState(
    AppState *app
)
{
    app->reviewSessionType = REVIEW_SESSION_SCHEDULED;
    app->diagnosticScrollOffset = 0;
    
    InitializeFlashcardView(&app->cardView);
    
    EditorView *editor = &app->editorView;
    
    ResetListScrollState(&editor->scroll);
    
    ClearEditorValidation(editor);
    
    BeginNewCardDraft(editor);
}

static BOOL ReadDeckCandidate(
    const char *deckFilePath,
    DeckCandidate *candidate
)
{
    if (candidate == NULL || deckFilePath == NULL ||
        deckFilePath[0] == '\0')
    {
        return FALSE;
    }
    
    *candidate = (DeckCandidate){0};
    
    DWORD pathLength = GetFullPathNameA(
        deckFilePath,
        sizeof(candidate->deckFilePath),
        candidate->deckFilePath,
        NULL
    );
    
    if (pathLength == 0 ||
        pathLength >= sizeof(candidate->deckFilePath))
    {
        return FALSE;
    }
    
    if (!BuildProgressFilePath(
            candidate->deckFilePath,
            candidate->progressFilePath,
            sizeof(candidate->progressFilePath)))
    {
        return FALSE;
    }
    
    char deckFileText[DECK_CONTENT_BUFFER_SIZE];
    
    candidate->status.fileLoaded =
        ReadDeckFile(
            candidate->deckFilePath,
            deckFileText,
            sizeof(deckFileText)
        );
    
    if (!candidate->status.fileLoaded)
    {
        return FALSE;
    }
    
    candidate->status.nameLoaded =
        ExtractDeckName(
            deckFileText,
            candidate->status.deckName,
            sizeof(candidate->status.deckName)
        );
    
    if (!candidate->status.nameLoaded)
    {
        return FALSE;
    }

    int parsedCardCount = CountDeckCards(deckFileText);
    
    if (parsedCardCount < 0 || parsedCardCount > MAX_CARDS)
    {
        return FALSE;
    }
    
    candidate->status.cardCountLoaded = TRUE;
    candidate->status.cardCount = parsedCardCount;
    
    candidate->deck.cardCount = (size_t)parsedCardCount;
    
    for (size_t i = 0; i < candidate->deck.cardCount; i++)
    {
        char cardId[64];
        char frontText[256];
        char backText[256];
        
        if (!ExtractCardFields(
                deckFileText,
                i,
                cardId,
                sizeof(cardId),
                frontText,
                sizeof(frontText),
                backText,
                sizeof(backText)))
        {
            // Discard incomplete candidate deck
            return FALSE;
        }
        
        InitializeFlashcard(
            &candidate->deck.cards[i],
            cardId,
            frontText,
            backText
        );
        
    }
    
    DWORD attributes = GetFileAttributesA(candidate->progressFilePath);
    
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        if (GetLastError() != ERROR_FILE_NOT_FOUND)
        {
            return FALSE;
        }
    }
    else
    {
        if (attributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            return FALSE;
        }
        
        candidate->status.progressLoaded =
            LoadDeckProgress(
                candidate->progressFilePath,
                &candidate->deck
            );
        
        if (!candidate->status.progressLoaded)
        {
            return FALSE;
        }
    }
    
    return TRUE;
}

static BOOL LoadActiveDeck(
    AppState *app,
    const char *deckFilePath
)
{
    if (app == NULL)
    {
        return FALSE;
    }
    
    DeckCandidate candidate;
    
    if (!ReadDeckCandidate(
            deckFilePath,
            &candidate))
    {
        return FALSE;
    }
    
    BuildDueReviewOrder(&candidate.deck);
    ShuffleReviewOrder(&candidate.deck);
    
    app->deck = candidate.deck;
    app->deckLoadStatus = candidate.status;
    
    strcpy(
        app->deckFilePath,
        candidate.deckFilePath
    );
    
    strcpy(
        app->progressFilePath,
        candidate.progressFilePath
    );
    
    app->reviewMode =
        app->deck.reviewCount > 0
            ? REVIEW_MODE_ACTIVE
            : REVIEW_MODE_NO_CARDS_DUE;
    
    ResetDeckViewState(app);
    
    return TRUE;
}

static void UpdateSelectedDeckPreview(
    DeckLibrary *library
)
{
    library->previewStatus = (DeckLoadStatus){0};
    library->previewProgressFilePath[0] = '\0';
    library->previewDueCount = 0;
    
    if (!HasValidDeckSelection(library))
    {
        return;
    }
    
    const char *selectedPath =
        library->filePaths[
            library->selection.selectedIndex
        ];
    
    DeckCandidate candidate;
    
    if (!ReadDeckCandidate(
            selectedPath,
            &candidate))
    {
        return;
    }
    
    library->previewStatus = candidate.status;
    
    library->previewDueCount = CountDueCards(&candidate.deck);
    
    strcpy(
        library->previewProgressFilePath,
        candidate.progressFilePath
    );
}

static void WarnAboutInterruptedProgressSave(
    HWND hwnd,
    const char *progressFilePath
)
{
    char temporaryPath[1024];
    
    if (!BuildProgressTemporaryPath(
            progressFilePath,
            temporaryPath,
            sizeof(temporaryPath)))
    {
        return;
    }
    
    DWORD attributes = GetFileAttributes(temporaryPath);
    
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return;
    }
    
    char message[1536];
    
    snprintf(
        message,
        sizeof(message),
        "A temporary progress path already exists:\n\n"
        "%s\n\n"
        "A previous save may have been interrupted.\n"
        "New progress cannot be saved while this "
        "path exists.\n\n"
        "Close all instances of RecallDeck and back "
        "up your progress files before attempting "
        "recovery.",
        temporaryPath
    );
    
    MessageBoxA(
        hwnd,
        message,
        "Possible Interrupted Save",
        MB_OK | MB_ICONWARNING
    );
}

static BOOL LoadDeckWithFeedback(
    HWND hwnd,
    AppState *app,
    const char *deckFilePath
)
{
    if (!LoadActiveDeck(app, deckFilePath))
    {
        MessageBoxA(
            hwnd,
            "Unable to load the selected deck.",
            "Deck Loading Error",
            MB_OK | MB_ICONERROR
        );
        
        return FALSE;
    }
    
    WarnAboutInterruptedProgressSave(
        hwnd,
        app->progressFilePath
    );
    
    return TRUE;
}

static void OpenDeckDialog(
    HWND hwnd,
    AppState *app
)
{
    char selectedPath[MAX_PATH] = {0};
    
    OPENFILENAMEA dialog = {0};
    
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd;
    
    dialog.lpstrFilter = "JSON deck files (*.json)\0*.json\0";
    
    dialog.nFilterIndex = 1;
    
    dialog.lpstrFile = selectedPath;
    dialog.nMaxFile = sizeof(selectedPath);
    
    dialog.lpstrInitialDir = "..\\decks";
    dialog.lpstrTitle = "Open RecallDeck Deck";
    
    dialog.Flags =
        OFN_FILEMUSTEXIST |
        OFN_PATHMUSTEXIST |
        OFN_HIDEREADONLY |
        OFN_NOCHANGEDIR;
    
    if (!GetOpenFileNameA(&dialog))
    {
        if (CommDlgExtendedError() != 0)
        {
            MessageBoxA(
                hwnd,
                "Unable to open the file selection dialog.",
                "Dialog Error",
                MB_OK | MB_ICONERROR
            );
        }
        
        return;
    }
    
    LoadDeckWithFeedback(
        hwnd,
        app,
        selectedPath
    );
}

/* =========================================================
   Public: initialization
   ========================================================= */

void InitializeApp(HWND hwnd, AppState *app)
{
    GetClientRect(hwnd, &app->clientRect);
    
    app->mode = APP_MODE_REVIEW;
    app->reviewMode = REVIEW_MODE_ACTIVE;
    
    app->diagnosticScrollOffset = 0;
    
    app->reviewSessionType = REVIEW_SESSION_SCHEDULED;
    
    InitializeFlashcardView(
        &app->cardView
    );
    
    if (!LoadActiveDeck(
            app,
            DEFAULT_DECK_FILE_PATH))
    {
        app->reviewMode = REVIEW_MODE_NO_CARDS_DUE;
        
        MessageBoxA(
            hwnd,
            "Unable to load the default deck.",
            "Deck Loading Error",
            MB_OK | MB_ICONERROR
        );
    }
    else
    {
        WarnAboutInterruptedProgressSave(
            hwnd,
            app->progressFilePath
        );
    }
}

BOOL InitializeEditorControls(
    HWND hwnd,
    AppState *app
)
{
    app->editorView.questionEdit = 
        CreateEditorTextField(
            hwnd,
            1001,
            WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_WANTRETURN,
            255
        );
    
    app->editorView.answerEdit = 
        CreateEditorTextField(
            hwnd,
            1002,
            WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_WANTRETURN,
            255
        );
    
    app->editorView.idEdit = 
        CreateEditorTextField(
            hwnd,
            1003,
            ES_AUTOHSCROLL,
            63
        );
    
    ResetListScrollState(&app->editorView.scroll);
    
    app->editorView.validationMessage = NULL;
    app->editorView.validationPassed = FALSE;
    app->editorView.validationPulseTicks = 0;
    
    return app->editorView.questionEdit != NULL &&
           app->editorView.answerEdit != NULL &&
           app->editorView.idEdit != NULL;
}

/* =========================================================
   Public: deck and review state
   ========================================================= */

Flashcard *GetCurrentCard(
    Deck *deck
)
{
    return &deck->cards[deck->currentIndex];
}

BOOL AdvanceDeck(Deck *deck)
{
    if (deck->cardCount == 0)
    {
        return FALSE;
    }
    
    if (deck->reviewPosition + 1 < deck->reviewCount)
    {
        deck->reviewPosition++;
        
        deck->currentIndex = deck->reviewOrder[deck->reviewPosition];
        
        return TRUE;
    }
    
    if (deck->retryPosition < deck->retryCount)
    {
        deck->currentIndex = deck->retryOrder[deck->retryPosition];
        
        deck->retryPosition++;
        
        return TRUE;
    }
    
    return FALSE;
}

void QueueRetryCard(
    Deck *deck,
    size_t cardIndex
)
{
    if (deck == NULL ||
        cardIndex >= deck->cardCount)
    {
        return;
    }
    
    CompactRetryQueue(deck);
    
    if (deck->retryCount >= MAX_CARDS)
    {
        return;
    }
    
    deck->retryOrder[deck->retryCount] = cardIndex;
    
    deck->retryCount++;
}

BOOL RecordReviewResult(
    AppState *app,
    CardReviewResult result
)
{
    if (app == NULL ||
        (result != CARD_REVIEW_MISSED &&
         result != CARD_REVIEW_GOT_IT))
    {
        return FALSE;
    }
    
    // Voluntary progress doesn't count toward progress
    if (app->reviewSessionType !=
        REVIEW_SESSION_SCHEDULED)
    {
        return TRUE;
    }
    
    if (app->deck.currentIndex >=
        app->deck.cardCount)
    {
        return FALSE;
    }
    
    Flashcard *card = GetCurrentCard(&app->deck);
    
    Flashcard originalCard = *card;
    
    if (result == CARD_REVIEW_MISSED)
    {
        card->misses++;
    }
    else if (result == CARD_REVIEW_GOT_IT)
    {
        card->hits++;
    }
    
    UpdateCardSchedule(card, result);
    
    if (!SaveCurrentProgress(app))
    {
        *card = originalCard;
        
        return FALSE;
    }
    
    return TRUE;
}

int SaveCurrentProgress(
    const AppState *app
)
{
    return SaveDeckProgress(
        app->progressFilePath,
        &app->deck
    );
}

/* =========================================================
   Public: interaction
   ========================================================= */

void UpdateFlashcardHover(
    FlashcardView *view,
    POINT mousePosition
)
{
    view->hoverTarget = CARD_HOVER_NONE;
    
    if (!PtInRect(&view->bounds, mousePosition))
    {
        return;
    }
    
    view->hoverTarget = CARD_HOVER_SURFACE;
    
    if (view->visibleSide == CARD_BACK)
    {
        RECT missedRect;
        RECT gotItRect;
        
        GetAnswerButtonRects(
            view,
            &missedRect,
            &gotItRect
        );
        
        if (PtInRect(&missedRect, mousePosition))
        {
            view->hoverTarget = CARD_HOVER_MISSED;
        }
        else if (PtInRect(&gotItRect, mousePosition))
        {
            view->hoverTarget = CARD_HOVER_GOT_IT;
        }
    }
}

void BeginFlashcardPress(
    FlashcardView *view,
    POINT mousePosition
)
{
    view->pressTarget = CARD_PRESS_SURFACE;
    
    if (view->visibleSide == CARD_BACK)
    {
        RECT missedRect;
        RECT gotItRect;
        
        GetAnswerButtonRects(
            view,
            &missedRect,
            &gotItRect
        );
        
        if (PtInRect(&missedRect, mousePosition))
        {
            view->pressTarget = CARD_PRESS_MISSED;
        }
        else if (PtInRect(&gotItRect, mousePosition))
        {
            view->pressTarget = CARD_PRESS_GOT_IT;
        }
    }
}

CardReviewResult HandleFlashcardClick(
    FlashcardView *view,
    POINT mousePosition
)
{
    if (view->visibleSide == CARD_FRONT)
    {
        view->visibleSide = CARD_BACK;
        return CARD_REVIEW_NONE;
    }
    
    RECT missedRect;
    RECT gotItRect;
    
    GetAnswerButtonRects(
        view,
        &missedRect,
        &gotItRect
    );
    
    if (PtInRect(&missedRect, mousePosition))
    {
        return CARD_REVIEW_MISSED;
    }
    else if (PtInRect(&gotItRect, mousePosition))
    {
        return CARD_REVIEW_GOT_IT;
    }
    
    return CARD_REVIEW_NONE;
}

BOOL HandleSessionCompleteClick(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    RECT reviewButtonRect;

    GetReviewAgainButtonRect(
        clientRect,
        &reviewButtonRect
    );

    if (PtInRect(
            &reviewButtonRect,
            mousePosition))
    {
        RestartReviewSession(app);

        return TRUE;
    }

    RECT resetButtonRect;

    GetResetProgressButtonRect(
        clientRect,
        &resetButtonRect
    );

    if (PtInRect(
            &resetButtonRect,
            mousePosition))
    {
        int resetChoice =
            MessageBox(
                NULL,
                "Reset all progress for this deck?",
                "Reset Progress",
                MB_YESNO | MB_ICONWARNING
            );

        if (resetChoice != IDYES)
        {
            return TRUE;
        }

        Deck candidateDeck = app->deck;
        
        ResetDeckProgress(&candidateDeck);
        
        if (!SaveDeckProgress(
                app->progressFilePath,
                &candidateDeck))
        {
            MessageBoxA(
                NULL,
                "Unable to reset saved progress.\n"
                "Your previous progress has been preserved.",
                "Progress Saving Error",
                MB_OK | MB_ICONERROR
            );
            
            return TRUE;
        }
        
        app->deck = candidateDeck;
        
        RestartReviewSession(app);

        return TRUE;
    }

    return FALSE;
}

BOOL HandleNoCardsDueClick(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    RECT buttonRect;
    
    GetReviewAgainButtonRect(
        clientRect,
        &buttonRect
    );
    
    if (!PtInRect(&buttonRect, mousePosition))
    {
        return FALSE;
    }
    
    StartPracticeSession(app);
    
    return TRUE;
}

BOOL HandleDiagnosticsScroll(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition,
    int wheelDelta
)
{
    RECT panelRect;
    
    GetDiagnosticsRect(
        clientRect,
        &app->deck,
        &panelRect
    );
    
    if (!PtInRect(&panelRect, mousePosition))
    {
        return FALSE;
    }
    
    int contentHeight = 
        GetDiagnosticsContentHeight(
            &app->deck
        );
    
    int panelHeight = panelRect.bottom - panelRect.top;
    
    int maxScrollOffset = contentHeight - panelHeight;
    
    if (maxScrollOffset < 0)
    {
        maxScrollOffset = 0;
    }
    
    if (wheelDelta > 0)
    {
        app->diagnosticScrollOffset -= DIAGNOSTIC_SCROLL_STEP;
    }
    else if (wheelDelta < 0)
    {
        app->diagnosticScrollOffset += DIAGNOSTIC_SCROLL_STEP;
    }
    
    if (app->diagnosticScrollOffset < 0)
    {
        app->diagnosticScrollOffset = 0;
    }
    
    if (app->diagnosticScrollOffset > maxScrollOffset)
    {
        app->diagnosticScrollOffset = maxScrollOffset;
    }
    
    return TRUE;
}

BOOL ClearEditorValidation(
    EditorView *editor
)
{
    BOOL hadFeedback = editor->validationMessage != NULL;
    
    if (editor->validationPulseTicks > 0)
    {
        KillTimer(
            GetParent(editor->idEdit),
            EDITOR_VALIDATION_TIMER_ID
        );
    }
    
    editor->validationMessage = NULL;
    editor->validationPassed = FALSE;
    editor->validationPulseTicks = 0;
    
    return hadFeedback;
}

BOOL HandleDecksClick(
    HWND hwnd,
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    DecksLayout layout;
    
    if (!GetDecksLayoutRects(
            clientRect,
            &layout))
    {
        return FALSE;
    }
    
    if (PtInRect(&layout.openDeckButton, mousePosition))
    {
        OpenDeckDialog(hwnd, app);
        
        return TRUE;
    }
    
    DeckLibrary *library = &app->deckLibrary;
    
    if (PtInRect(&layout.loadDeckButton, mousePosition))
    {
        // Reject the click if selection is invalid
        if (!HasValidDeckSelection(library))
        {
            return FALSE;
        }
        
        // Retrieve the selected deck's file path
        const char *selectedPath =
            library->filePaths[library->selection.selectedIndex];
        
        // Load the deck and return the result
        return LoadDeckWithFeedback(hwnd, app, selectedPath);
    }
    
    if (!library->scanSucceeded)
    {
        return FALSE;
    }
    
    size_t clickedIndex;
    
    if (!GetListHitIndex(
            &layout.deckList,
            library->deckCount,
            &library->scroll,
            mousePosition,
            &clickedIndex))
    {
        return FALSE;
    }
    
    if (!UpdateListSelection(
            &library->selection,
            library->deckCount,
            clickedIndex))
    {
        return FALSE;
    }
    
    UpdateSelectedDeckPreview(library);
    
    return TRUE;
}

BOOL HandleEditorCardClick(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    EditorLayout layout;
    
    GetEditorLayoutRects(
        clientRect,
        &layout
    );
    
    EditorView *editor = &app->editorView;
    
    if (PtInRect(&layout.newCard, mousePosition))
    {
        ClearEditorValidation(editor);
        
        BeginNewCardDraft(editor);
        
        SetFocus(editor->idEdit);
        
        return TRUE;
    }
    
    if (PtInRect(&layout.save, mousePosition))
    {
        const char *errorMessage = NULL;
        
        if (!app->deckLoadStatus.fileLoaded)
        {
            errorMessage = "No deck is currently loaded";
        }
        else if (!editor->selection.hasSelection &&
                 app->deck.cardCount >= MAX_CARDS)
        {
            errorMessage = "Deck is at maximum capacity";
        }
        else
        {
            char id[sizeof(app->deck.cards[0].id)] = {0};
            char question[sizeof(app->deck.cards[0].frontText)] = {0};
            char answer[sizeof(app->deck.cards[0].backText)] = {0};
            
            GetWindowTextA(
                editor->idEdit,
                id,
                sizeof(id)
            );
            
            GetWindowTextA(
                editor->questionEdit,
                question,
                sizeof(question)
            );
            
            GetWindowTextA(
                editor->answerEdit,
                answer,
                sizeof(answer)
            );
            
            if (!editor->selection.hasSelection)
            {
                errorMessage = ValidateNewCardId(
                    &app->deck,
                    id
                );
            }
            else
            {
                if (!HasValidListSelection(
                        &editor->selection,
                        app->deck.cardCount))
                {
                    errorMessage = "Invalid card selection.";
                }
                else if (strcmp(
                    id,
                    app->deck.cards[editor->selection.selectedIndex].id
                ) != 0)
                {
                    errorMessage = "An existing card's ID cannot be changed.";
                }
            }
            
            
            if (errorMessage == NULL)
            {
                if (!HasNonWhitespaceText(question))
                {
                    errorMessage = "Question cannot be empty.";
                }
                else if (!HasNonWhitespaceText(answer))
                {
                    errorMessage = "Answer cannot be empty.";
                }
            }
        }
        
        BeginEditorValidationFeedback(
            editor,
            errorMessage
        );
        
        return TRUE;
    }
    
    size_t clickedIndex;
    
    if (!GetListHitIndex(
            &layout.cardList,
            app->deck.cardCount,
            &editor->scroll,
            mousePosition,
            &clickedIndex))
    {
        return FALSE;
    }
    
    ClearEditorValidation(editor);
    
    if(!UpdateListSelection(
            &editor->selection,
            app->deck.cardCount,
            clickedIndex))
        {
            return FALSE;
        }
    
    const Flashcard *card =
        &app->deck.cards[clickedIndex];
    
    SetWindowTextA(
        editor->idEdit,
        card->id
    );
    
    SendMessage(
        editor->idEdit,
        EM_SETREADONLY,
        TRUE,
        0
    );
    
    SetWindowTextA(
        editor->questionEdit,
        card->frontText
    );
    
    SetWindowTextA(
        editor->answerEdit,
        card->backText
    );
    
    return TRUE;
}

BOOL HandleModeTabClick(
    AppState *app,
    POINT mousePosition
)
{
    RECT reviewRect;
    RECT deckRect;
    RECT editorRect;
    
    GetModeTabRects(
        &reviewRect,
        &deckRect,
        &editorRect
    );
    
    if (PtInRect(
            &reviewRect,
            mousePosition))
    {
        app->mode = APP_MODE_REVIEW;
        return TRUE;
    }
    
    if (PtInRect(
            &deckRect,
            mousePosition))
    {
        app->mode = APP_MODE_DECK_SELECT;
        RefreshDeckLibrary(&app->deckLibrary);
        return TRUE;
    }
    
    if (PtInRect(
            &editorRect,
            mousePosition))
    {
        app->mode = APP_MODE_EDITOR;
        return TRUE;
    }
    
    return FALSE;
}

void UpdateEditorControls(
    HWND hwnd,
    AppState *app
)
{
    EditorView *editor = &app->editorView;
    
    if (editor->questionEdit == NULL ||
        editor->answerEdit == NULL ||
        editor->idEdit == NULL)
    {
        return;
    }
    
    if (app->mode != APP_MODE_EDITOR)
    {
        ShowWindow(editor->questionEdit, SW_HIDE);
        ShowWindow(editor->answerEdit, SW_HIDE);
        ShowWindow(editor->idEdit, SW_HIDE);
        
        return;
    }
    
    RECT clientRect;
    
    GetClientRect(hwnd, &clientRect);
    
    EditorLayout layout;
    
    GetEditorLayoutRects(
        &clientRect,
        &layout
    );
    
    ClampListScrollState(
        &layout.cardList,
        app->deck.cardCount,
        &editor->scroll
    );
    
    MoveWindow(
        editor->idEdit,
        layout.id.left,
        layout.id.top,
        layout.id.right - layout.id.left,
        layout.id.bottom - layout.id.top,
        TRUE
    );
    
    MoveWindow(
        editor->questionEdit,
        layout.question.left,
        layout.question.top,
        layout.question.right - layout.question.left,
        layout.question.bottom - layout.question.top,
        TRUE
    );
    
    MoveWindow(
        editor->answerEdit,
        layout.answer.left,
        layout.answer.top,
        layout.answer.right - layout.answer.left,
        layout.answer.bottom - layout.answer.top,
        TRUE
    );
    
    ShowWindow(editor->questionEdit, SW_SHOW);
    ShowWindow(editor->answerEdit, SW_SHOW);
    ShowWindow(editor->idEdit, SW_SHOW);
}

void ClampDeckLibraryScroll(
    AppState *app,
    const RECT *clientRect
)
{
    DecksLayout layout;
    
    if (!GetDecksLayoutRects(
            clientRect,
            &layout))
    {
        return;
    }
    
    DeckLibrary *library = &app->deckLibrary;
    
    ClampListScrollState(
        &layout.deckList,
        library->deckCount,
        &library->scroll
    );
}

BOOL HandleDecksScroll(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition,
    int wheelDelta
)
{
    DecksLayout layout;
    
    if (!GetDecksLayoutRects(
            clientRect,
            &layout))
    {
        return FALSE;
    }
    
    if (!PtInRect(&layout.deckList, mousePosition))
    {
        return FALSE;
    }
    
    DeckLibrary *library = &app->deckLibrary;
    
    if (!library->scanSucceeded)
    {
        return FALSE;
    }
    
    return UpdateListWheelScroll(
        &layout.deckList,
        library->deckCount,
        wheelDelta,
        &library->scroll
    );
}

BOOL HandleEditorScroll(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition,
    int wheelDelta
)
{
    EditorLayout layout;
    
    GetEditorLayoutRects(
        clientRect,
        &layout
    );
    
    if (!PtInRect(&layout.cardList, mousePosition))
    {
        return FALSE;
    }
    
    EditorView *editor = &app->editorView;
    
    return UpdateListWheelScroll(
        &layout.cardList,
        app->deck.cardCount,
        wheelDelta,
        &editor->scroll
    );
}

BOOL BeginDecksScrollbarDrag(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    DeckLibrary *library = &app->deckLibrary;
    
    DecksLayout layout;
    
    if (!GetDecksLayoutRects(
            clientRect,
            &layout))
    {
        return FALSE;
    }
    
    if (!library->scanSucceeded)
    {
        return FALSE;
    }
    
    return BeginListScrollbarDrag(
        &layout.deckList,
        library->deckCount,
        mousePosition,
        &library->scroll
    );
    
}

BOOL UpdateDecksScrollbarDrag(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    DeckLibrary *library = &app->deckLibrary;
    
    if (!library->scroll.isScrollbarDragging ||
        !library->scanSucceeded)
    {
        return FALSE;
    }
    
    DecksLayout layout;
    
    if (!GetDecksLayoutRects(clientRect, &layout))
    {
        return FALSE;
    }
    
    return UpdateListScrollbarDrag(
        &layout.deckList,
        library->deckCount,
        mousePosition.y,
        &library->scroll
    );
}

BOOL BeginEditorScrollbarDrag(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    EditorView *editor = &app->editorView;
    
    EditorLayout layout;
    
    GetEditorLayoutRects(
        clientRect,
        &layout
    );
    
    return BeginListScrollbarDrag(
        &layout.cardList,
        app->deck.cardCount,
        mousePosition,
        &editor->scroll
    );
}

BOOL UpdateEditorScrollbarDrag(
    AppState *app,
    const RECT *clientRect,
    POINT mousePosition
)
{
    EditorLayout layout;
    
    GetEditorLayoutRects(
        clientRect,
        &layout
    );
    
    EditorView *editor = &app->editorView;
    
    if (!editor->scroll.isScrollbarDragging)
    {
        return FALSE;
    }
    
    return UpdateListScrollbarDrag(
        &layout.cardList,
        app->deck.cardCount,
        mousePosition.y,
        &editor->scroll
    );
}

BOOL EndScrollbarDrag(
    AppState *app
)
{
    BOOL wasDragging =
        app->deckLibrary.scroll.isScrollbarDragging ||
        app->editorView.scroll.isScrollbarDragging;
    
    app->deckLibrary.scroll.isScrollbarDragging = FALSE;
    app->deckLibrary.scroll.scrollbarDragOffset = 0;
    
    app->editorView.scroll.isScrollbarDragging = FALSE;
    app->editorView.scroll.scrollbarDragOffset = 0;
    
    return wasDragging;
}

/* =========================================================
   Public: drawing
   ========================================================= */

void DrawFlashcard(
    HDC hdc,
    const Flashcard *card,
    const FlashcardView *view
)
{
    DrawCardBackground(hdc, view);
    
    DrawCardText(hdc, card, view);
    
    if (view->visibleSide == CARD_FRONT)
    {
        DrawRevealHint(hdc, view);
    }
    else
    {
        DrawAnswerControls(hdc, view);
    }
    
}

void DrawSessionProgress(
    HDC hdc,
    const Deck *deck,
    const RECT *clientRect
)
{
    if (deck->cardCount == 0)
    {
        return;
    }
    
    RECT contentRect;
    
    GetMainContentRect(
        clientRect,
        &contentRect
    );
    
    RECT progressRect = contentRect;
    
    progressRect.right = progressRect.left + 160;
    
    progressRect.bottom = progressRect.top + 30;
    
    char progressText[64];
    
    if (deck->retryPosition > 0)
    {
        snprintf(
            progressText,
            sizeof(progressText),
            "Retry %u of %u",
            (unsigned int)deck->retryPosition,
            (unsigned int)deck->retryCount
        );
    }
    else
    {
        snprintf(
            progressText,
            sizeof(progressText),
            "Card %u of %u",
            (unsigned int)(deck->reviewPosition + 1),
            (unsigned int)deck->reviewCount
        );
    }
    
    int oldBackgroundMode =
        SetBkMode(hdc, TRANSPARENT);
    
    DrawText(hdc,
        progressText,
        -1,
        &progressRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    SetBkMode(hdc, oldBackgroundMode);
}

void DrawSessionComplete(
    HDC hdc,
    const RECT *clientRect
)
{
    RECT messageRect = *clientRect;
    
    messageRect.bottom = (clientRect->top + clientRect->bottom) / 2;
    
    DrawText(
        hdc,
        "Review Complete",
        -1,
        &messageRect,
        DT_CENTER | DT_BOTTOM | DT_SINGLELINE
    );
    
    RECT buttonRect;
    
    GetReviewAgainButtonRect(
        clientRect,
        &buttonRect
    );
    
    HBRUSH oldBrush =
        (HBRUSH)SelectObject(
            hdc,
            GetStockObject(LTGRAY_BRUSH)
        );
    
    Rectangle(
        hdc,
        buttonRect.left,
        buttonRect.top,
        buttonRect.right,
        buttonRect.bottom
    );
    
    DrawText(
        hdc,
        "Review Again",
        -1,
        &buttonRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    RECT resetButtonRect;

    GetResetProgressButtonRect(
        clientRect,
        &resetButtonRect
    );

    Rectangle(
        hdc,
        resetButtonRect.left,
        resetButtonRect.top,
        resetButtonRect.right,
        resetButtonRect.bottom
    );

    DrawText(
        hdc,
        "Reset Progress",
        -1,
        &resetButtonRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    SelectObject(hdc, oldBrush);
}

void DrawNoCardsDue(
    HDC hdc,
    const RECT *clientRect
)
{
    RECT messageRect = *clientRect;
    
    messageRect.bottom = (clientRect->top + clientRect->bottom) / 2;
    
    DrawText(
        hdc,
        "No cards due",
        -1,
        &messageRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    RECT buttonRect;
    
    GetReviewAgainButtonRect(
        clientRect,
        &buttonRect
    );
    
    HBRUSH oldBrush =
        (HBRUSH)SelectObject(
            hdc,
            GetStockObject(LTGRAY_BRUSH)
        );
    
    Rectangle(
        hdc,
        buttonRect.left,
        buttonRect.top,
        buttonRect.right,
        buttonRect.bottom
    );
    
    DrawText(
        hdc,
        "Practice Anyway",
        -1,
        &buttonRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );
    
    SelectObject(hdc, oldBrush);
}

void DrawDiagnostics(
    HDC hdc,
    const RECT *clientRect,
    const Deck *deck,
    int scrollOffset
)
{
    RECT panelRect;
    
    GetDiagnosticsRect(
        clientRect,
        deck,
        &panelRect
    );
    
    HBRUSH oldBrush =
        (HBRUSH)SelectObject(
            hdc,
            GetStockObject(LTGRAY_BRUSH)
        );
    
    HPEN oldPen = 
        (HPEN)SelectObject(
            hdc, GetStockObject(BLACK_PEN)
        );
    
    Rectangle(
        hdc,
        panelRect.left,
        panelRect.top,
        panelRect.right,
        panelRect.bottom
    );
    
    RECT textRect = panelRect;
    
    InflateRect(
        &textRect,
        -12,
        -12
    );
    
    int contentHeight = GetDiagnosticsContentHeight(deck);
    
    int panelHeight = panelRect.bottom - panelRect.top;
    
    int overflowHeight = contentHeight - panelHeight;
    
    if (overflowHeight > 0)
    {
        textRect.bottom += overflowHeight;
    }
    
    OffsetRect(
        &textRect,
        0,
        -scrollOffset
    );
    
    char diagnosticText[4096] = "";
    
    size_t used = 0;
    
    AppendDiagnosticText(
        diagnosticText,
        sizeof(diagnosticText),
        &used,
        "CARD DEBUG\n\n"
    );
    
    AppendDiagnosticText(
        diagnosticText,
        sizeof(diagnosticText),
        &used,
        "Retries queued: %u\n\n",
        (unsigned int)deck->retryCount
    );
    
    AppendDiagnosticText(
        diagnosticText,
        sizeof(diagnosticText),
        &used,
        "Retry order:"
    );
    
    for (size_t i = 0; i < deck->retryCount; i++)
    {
        if (!AppendDiagnosticText(
                diagnosticText,
                sizeof(diagnosticText),
                &used,
                " %u",
                (unsigned int)deck->retryOrder[i]))
        {
            break;
        }
    }
    
    AppendDiagnosticText(
        diagnosticText,
        sizeof(diagnosticText),
        &used,
        "\n\n"
    );
    
    for (size_t i = 0; i < deck->cardCount; i++)
    {
        const Flashcard *card = &deck->cards[i];
        
        unsigned int reviewWeight = GetCardReviewWeight(card);
        
        if (!AppendDiagnosticText(
                diagnosticText,
                sizeof(diagnosticText),
                &used,
                "%c [%u] H:%u M:%u W:%u Due:%c\n",
                i == deck->currentIndex ? '>' : ' ',
                (unsigned int)i,
                card->hits,
                card->misses,
                reviewWeight,
                IsCardDue(card)
                    ? 'Y'
                    : 'N'))
        {
            break;
        }
    }
    
    int oldBackgroundMode =
        SetBkMode(
            hdc,
            TRANSPARENT
        );
    
    int savedDC = SaveDC(hdc);
    
    IntersectClipRect(
        hdc,
        panelRect.left,
        panelRect.top,
        panelRect.right,
        panelRect.bottom
    );
    
    DrawText(
        hdc,
        diagnosticText,
        -1, &textRect,
        DT_LEFT | DT_TOP
    );
    
    RestoreDC(hdc, savedDC);
    
    DrawDiagnosticsScrollIndicator(
        hdc,
        &panelRect,
        deck,
        scrollOffset
    );
    
    SetBkMode(hdc, oldBackgroundMode);
    
    SelectObject(hdc, oldPen);
    
    SelectObject(hdc, oldBrush);
}

void DrawDeckLoadStatus(
    HDC hdc,
    const DeckLoadStatus *status
)
{
    int x = 20;
    int y = 60;
    int rowSpacing = 22;
    
    DrawStatusRow(
        hdc,
        x,
        y,
        status->fileLoaded,
        "Deck file"
    );
    
    y += rowSpacing;
    
    DrawStatusRow(
        hdc,
        x,
        y,
        status->nameLoaded,
        status->nameLoaded
            ? status->deckName
            : "Deck name unavailable"
    );
    
    y += rowSpacing;
    
    char cardCountLabel[64];
    
    if (status->cardCountLoaded)
    {
        snprintf(
            cardCountLabel,
            sizeof(cardCountLabel),
            "%d cards",
            status->cardCount
        );
    }
    else
    {
        snprintf(
            cardCountLabel,
            sizeof(cardCountLabel),
            "Card count unavailable"
        );
    }
    
    DrawStatusRow(
        hdc,
        x,
        y,
        status->cardCountLoaded,
        cardCountLabel
    );
    
    y += rowSpacing;

    DrawStatusRow(
        hdc,
        x,
        y,
        status->progressLoaded,
        status->progressLoaded
            ? "Progress loaded"
            : "Progress unavailable"
    );
}

void DrawModeTabs(
    HDC hdc,
    AppMode mode
)
{
    RECT reviewRect;
    RECT deckRect;
    RECT editorRect;
    
    GetModeTabRects(
        &reviewRect,
        &deckRect,
        &editorRect
    );
    
    DrawModeTab(
        hdc,
        &reviewRect,
        "Review",
        mode == APP_MODE_REVIEW
    );
    
    DrawModeTab(
        hdc,
        &deckRect,
        "Decks",
        mode == APP_MODE_DECK_SELECT
    );
    
    DrawModeTab(
        hdc,
        &editorRect,
        "Editor",
        mode == APP_MODE_EDITOR
    );
}

void DrawDecksShell(
    HDC hdc,
    const RECT *clientRect,
    const AppState *app
)
{
    DecksLayout layout;
    
    if (!GetDecksLayoutRects(
            clientRect,
            &layout))
    {
        return;
    }
    
    FrameRect(
        hdc,
        &layout.deckList,
        (HBRUSH)GetStockObject(BLACK_BRUSH)
    );
    
    DrawDeckLibraryList(
        hdc,
        &layout.deckList,
        &app->deckLibrary,
        app->deckLoadStatus.fileLoaded
            ? app->deckFilePath
            : NULL
    );
    
    DrawListScrollbar(
        hdc,
        &layout.deckList,
        app->deckLibrary.deckCount,
        app->deckLibrary.scroll.firstVisibleRow
    );
    
    FrameRect(
        hdc,
        &layout.activeDeckPanel,
        (HBRUSH)GetStockObject(BLACK_BRUSH)
    );
    
    int oldBackgroundMode =
        SetBkMode(hdc, TRANSPARENT);
    
    DrawTextA(
        hdc,
        "Deck library",
        -1,
        &layout.libraryHeading,
        DT_LEFT | DT_VCENTER |
        DT_SINGLELINE | DT_NOPREFIX
    );
    
    char libraryStatusText[64];
    
    const DeckLibrary *library = &app->deckLibrary;
    
    snprintf(
        libraryStatusText,
        sizeof(libraryStatusText),
        !library->scanSucceeded
            ? "Library unavailable"
            : library->incomplete
                ? "%zu decks (partial)"
                : "%zu decks available",
        library->deckCount
    );
    
    DrawTextA(
        hdc,
        libraryStatusText,
        -1,
        &layout.libraryStatus,
        DT_LEFT | DT_VCENTER |
        DT_SINGLELINE | DT_NOPREFIX
    );
    
    BOOL hasSelection = HasValidDeckSelection(library);
    
    BOOL selectedIsActive =
        hasSelection &&
        app->deckLoadStatus.fileLoaded &&
        _stricmp(
            library->filePaths[library->selection.selectedIndex],
            app->deckFilePath
        ) == 0;
    
    BOOL usePreview =
        hasSelection && !selectedIsActive;
    
    const DeckLoadStatus *status =
        usePreview
            ? &library->previewStatus
            : &app->deckLoadStatus;
    
    const char *deckPath =
        usePreview
            ? library->filePaths[library->selection.selectedIndex]
            : app->deckFilePath;
    
    const char *progressPath =
        usePreview
            ? library->previewProgressFilePath
            : app->progressFilePath;
    
    DrawTextA(
        hdc,
        !hasSelection
            ? "Currently loaded deck"
            : selectedIsActive
                ? "Selected deck (active)"
                : "Selected deck (inactive)",
        -1,
        &layout.panelHeading,
        DT_LEFT | DT_VCENTER |
        DT_SINGLELINE | DT_NOPREFIX
    );
    
    char textBuffer[MAX_PATH + 32];
    
    const UINT textFormat =
        DT_LEFT | DT_VCENTER |
        DT_SINGLELINE | DT_NOPREFIX |
        DT_END_ELLIPSIS;
    
    snprintf(
        textBuffer,
        sizeof(textBuffer),
        "Deck name: %s",
        status->nameLoaded
            ? status->deckName
            : "Unavailable"
    );
    
    DrawTextA(
        hdc,
        textBuffer,
        -1,
        &layout.deckName,
        textFormat
    );
    
    if (status->cardCountLoaded)
    {
        snprintf(
            textBuffer,
            sizeof(textBuffer),
            "Cards: %d",
            status->cardCount
        );
    }
    else
    {
        snprintf(
            textBuffer,
            sizeof(textBuffer),
            "Cards: Unavailable"
        );
    }
    
    DrawTextA(
        hdc,
        textBuffer,
        -1,
        &layout.cardCount,
        textFormat
    );
    
    if (status->cardCountLoaded)
    {
        size_t dueCount =
            usePreview
                ? library->previewDueCount
                : CountDueCards(&app->deck);
        
        snprintf(
            textBuffer,
            sizeof(textBuffer),
            "Cards due: %zu",
            dueCount
        );
    }
    else
    {
        snprintf(
            textBuffer,
            sizeof(textBuffer),
            "Cards due: Unavailable"
        );
    }
    
    DrawTextA(
        hdc,
        textBuffer,
        -1,
        &layout.dueCount,
        textFormat
    );
    
    snprintf(
        textBuffer,
        sizeof(textBuffer),
        "Deck file: %s",
        deckPath[0] != '\0'
            ? GetFileNameFromPath(deckPath)
            : "None"
    );
    
    DrawTextA(
        hdc,
        textBuffer,
        -1,
        &layout.deckFile,
        textFormat
    );
    
    snprintf(
        textBuffer,
        sizeof(textBuffer),
        "Progress file: %s",
        progressPath[0] != '\0'
            ? GetFileNameFromPath(progressPath)
            : "None"
    );
    
    DrawTextA(
        hdc,
        textBuffer,
        -1,
        &layout.progressFile,
        textFormat
    );
    
    BOOL canLoad =
        HasValidDeckSelection(library);
    
    COLORREF oldTextColor =
        SetTextColor(
            hdc,
            GetSysColor(
                canLoad
                    ? COLOR_WINDOWTEXT
                    : COLOR_GRAYTEXT
            )
        );
    
    DrawModeTab(
        hdc,
        &layout.loadDeckButton,
        "Load Selected Deck",
        FALSE
    );
    
    SetTextColor(hdc, oldTextColor);
    
    DrawModeTab(
        hdc,
        &layout.openDeckButton,
        "Open Deck...",
        FALSE
    );
    
    SetBkMode(hdc, oldBackgroundMode);
}

void DrawEditorShell(
    HDC hdc,
    const RECT *clientRect,
    const Deck *deck,
    const EditorView *editor
)
{
    EditorLayout layout;
    
    GetEditorLayoutRects(
        clientRect,
        &layout
    );
    
    Rectangle(
        hdc,
        layout.cardList.left,
        layout.cardList.top,
        layout.cardList.right,
        layout.cardList.bottom
    );
    
    RECT cardsLabelRect =
    {
        layout.cardList.left,
        layout.cardList.top - 24,
        layout.cardList.right,
        layout.cardList.top
    };
    
    DrawEditorCardList(
        hdc,
        &layout.cardList,
        deck,
        editor
    );
    
    DrawListScrollbar(
        hdc,
        &layout.cardList,
        deck->cardCount,
        editor->scroll.firstVisibleRow
    );
    
    RECT idLabelRect =
    {
        layout.id.left,
        layout.id.top - 24,
        layout.id.right,
        layout.id.top
    };
    
    Rectangle(
        hdc,
        layout.question.left,
        layout.question.top,
        layout.question.right,
        layout.question.bottom
    );
    
    RECT questionLabelRect =
    {
        layout.question.left,
        layout.question.top - 24,
        layout.question.right,
        layout.question.top
    };
    
    Rectangle(
        hdc,
        layout.answer.left,
        layout.answer.top,
        layout.answer.right,
        layout.answer.bottom
    );
    
    RECT answerLabelRect =
    {
        layout.answer.left,
        layout.answer.top - 24,
        layout.answer.right,
        layout.answer.top
    };
    
    Rectangle(
        hdc,
        layout.newCard.left,
        layout.newCard.top,
        layout.newCard.right,
        layout.newCard.bottom
    );
    
    DrawEditorSaveBackground(
        hdc,
        &layout.save,
        editor
    );
    
    Rectangle(
        hdc,
        layout.delete.left,
        layout.delete.top,
        layout.delete.right,
        layout.delete.bottom
    );
    
    int oldBackgroundMode =
        SetBkMode(
            hdc,
            TRANSPARENT
        );
    
    DrawText(
        hdc,
        "Cards",
        -1,
        &cardsLabelRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "Card ID",
        -1,
        &idLabelRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "Question",
        -1,
        &questionLabelRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "Answer",
        -1,
        &answerLabelRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "New Card",
        -1,
        &layout.newCard,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "Save",
        -1,
        &layout.save,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    DrawText(
        hdc,
        "Delete",
        -1,
        &layout.delete,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE
    );
    
    if (editor->validationMessage != NULL &&
        layout.feedback.right > layout.feedback.left)
    {
        COLORREF oldTextColor =
            SetTextColor(
                hdc,
                editor->validationPassed
                    ? RGB(45, 110, 65)
                    : RGB(165, 45, 45)
            );
            
        DrawTextA(
            hdc,
            editor->validationMessage,
            -1,
            &layout.feedback,
            DT_LEFT | DT_WORDBREAK | DT_NOPREFIX
        );
        
        SetTextColor(hdc, oldTextColor);
    }
    
    SetBkMode(
        hdc,
        oldBackgroundMode
    );
}