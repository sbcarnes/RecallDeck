#include <stdio.h>
#include <string.h>

#include "deck_io.h"

static int testsPassed = 0;
static int testsFailed = 0;

// Custom helper instead of standard C assert()
// so the program keeps running subsequent tests
// following an individual test failing
static void Expect(
    const char *testName,
    int condition
)
{
    if (condition)
    {
        printf("PASS: %s\n", testName);
        testsPassed++;
    }
    else
    {
        printf("FAIL: %s\n", testName);
        testsFailed++;
    }
}

static void TestProgressRoundTrip(void)
{
    const char *filePath = "tests/progress_fixture.tmp";
    
    Deck original = {0};
    Deck restored = {0};
    
    original.cardCount = 1;
    restored.cardCount = 1;
    
    Flashcard *source = &original.cards[0];
    Flashcard *destination = &restored.cards[0];
    
    strcpy(source->id, "test_card");
    strcpy(destination->id, "test_card");
    
    source->hits = 7;
    source->misses = 2;
    source->streak = 3;
    source->intervalDays = 8;
    
    strcpy(source->dueDate, "2030-01-15");
    
    int saved = SaveDeckProgress(
        filePath,
        &original
    );
    
    Expect(
        "Save progress fixture",
        saved == 1
    );
    
    if (!saved)
    {
        remove(filePath);
        return;
    }
    
    int loaded = LoadDeckProgress(
        filePath,
        &restored
    );
    
    Expect(
        "Load saved progress",
        loaded == 1
    );
    
    Expect(
        "Restore numerical progress fields",
        loaded == 1 &&
        destination->hits == source->hits &&
        destination->misses == source->misses &&
        destination->streak == source->streak &&
        destination->intervalDays ==
            source->intervalDays
    );
    
    Expect(
        "Restore saved due data",
        loaded ==1 &&
        strcmp(
            destination->dueDate,
            source->dueDate
        ) == 0
    );
    
    Expect(
        "Remove progress fixture",
        remove(filePath) == 0
    );
}

static void TestProgressTemporaryPath(void)
{
    char path[32];
    char exact[7];
    char small[6];
    
    Expect(
        "Build temporary progress path",
        BuildProgressTemporaryPath(
            "deck.json",
            path,
            sizeof(path)
        ) &&
        strcmp(path, "deck.json.tmp") == 0
    );
    
    Expect(
        "Temporary path fits exactly",
        BuildProgressTemporaryPath(
            "ab",
            exact,
            sizeof(exact)
        ) &&
        strcmp(exact, "ab.tmp") == 0
    );
    
    Expect(
        "Reject insufficient temporary path capacity",
        !BuildProgressTemporaryPath(
            "ab",
            path,
            sizeof(small)
        )
    );
    
    Expect(
        "Reject invalid temporary path arguments",
        !BuildProgressTemporaryPath(
            NULL, path, sizeof(path)
        ) &&
        !BuildProgressTemporaryPath(
            "", path, sizeof(path)
        ) &&
        !BuildProgressTemporaryPath(
            "ab", NULL, sizeof(path)
        ) &&
        !BuildProgressTemporaryPath(
            "ab", path, 0
        )
    );
}

static void TestOrphanedProgress(void)
{
    const char *filePath = "tests/orphan_progress_fixture.tmp";
    
    Deck original = {0};
    Deck restored = {0};
    
    original.cardCount = 2;
    restored.cardCount = 2;
    
    strcpy(original.cards[0].id, "removed_card");
    original.cards[0].hits = 99;
    
    strcpy(original.cards[1].id, "retained_card");
    original.cards[1].hits = 7;
    original.cards[1].misses = 2;
    original.cards[1].streak = 3;
    original.cards[1].intervalDays = 8;
    
    strcpy(
        original.cards[1].dueDate,
        "2030-01-15"
    );
    
    strcpy(restored.cards[0].id, "retained_card");
    strcpy(restored.cards[1].id, "new_card");
    
    int saved = SaveDeckProgress(
        filePath,
        &original
    );
    
    Expect(
        "Save orphaned progress fixture",
        saved == 1
    );
    
    if (!saved)
    {
        remove(filePath);
        return;
    }
    
    int loaded = LoadDeckProgress(
        filePath,
        &restored
    );
    
    Expect(
        "Load progress containing removed card",
        loaded == 1
    );
    
    const Flashcard *card = &restored.cards[0];
    
    Expect(
        "Restore retained card progress",
        card->hits == 7 &&
        card->misses == 2 &&
        card->streak == 3 &&
        card->intervalDays == 8 &&
        strcmp(card->dueDate, "2030-01-15") == 0
    );
    
    card = &restored.cards[1];
    
    Expect(
        "Leave new card progress untouched",
        card->hits == 0 &&
        card->misses == 0 &&
        card->streak == 0 &&
        card->intervalDays == 0 &&
        card->dueDate[0] == '\0'
    );
    
    Expect(
        "Remove orphaned progress fixture",
        remove(filePath) == 0
    );
}

static void TestTransactionalSave(void)
{
    const char *filePath =
        "tests/transaction_fixture.tmp";
    
    const char *temporaryPath =
        "tests/transaction_fixture.tmp.tmp";
    
    Deck original = {0};
    Deck restored = {0};
    
    original.cardCount = 1;
    restored.cardCount = 1;
    
    strcpy(original.cards[0].id, "test_card");
    strcpy(restored.cards[0].id, "test_card");
    
    original.cards[0].hits = 7;
    
    int saved = SaveDeckProgress(
        filePath,
        &original
    );
    
    Expect(
        "Create original progress file",
        saved == 1
    );
    
    if (!saved)
    {
        return;
    }
    
    // Simulate an occupied temporary file
    FILE *blocker = fopen(temporaryPath, "wb");
    
    Expect(
        "Create temporary file blocker",
        blocker != NULL
    );
    
    if (blocker == NULL)
    {
        remove(filePath);
        return;
    }
    
    fputs("occuped", blocker);
    fclose(blocker);
    
    original.cards[0].hits = 11;
    
    Expect(
        "Reject save when temporary file exists",
        SaveDeckProgress(filePath, &original) == 0
    );
    
    Expect(
        "Preserve original progress after failed save",
        LoadDeckProgress(filePath, &restored) == 1 &&
        restored.cards[0].hits == 7
    );
    
    char buffer[32];
    
    Expect(
        "Preserve existing temporary file",
        ReadDeckFile(
            temporaryPath,
            buffer,
            sizeof(buffer)
        ) == 1 &&
        strcmp(buffer, "occuped") == 0
    );
    
    Expect(
        "Remove temporary file blocker",
        remove(temporaryPath) == 0
    );
    
    Expect(
        "Replace existing progress successfully",
        SaveDeckProgress(filePath, &original) == 1
    );
    
    Expect(
        "Restore updated progress",
        LoadDeckProgress(filePath, &restored) == 1 &&
        restored.cards[0].hits == 11
    );
    
    FILE *remaining = fopen(temporaryPath, "rb");
    
    Expect(
        "Temporary file no longer exists",
        remaining == NULL
    );
    
    if (remaining != NULL)
    {
        fclose(remaining);
        remove(temporaryPath);
    }
    
    Expect(
        "Remove transactional save fixture",
        remove(filePath) == 0
    );
}

static void TestDeckContentRoundTrip(void)
{
    const char *filePath = "tests/content_fixture.tmp";
    const char *deckName = "Test Deck";
    
    Deck original = {0};
    original.cardCount = 2;
    
    strcpy(original.cards[0].id, "card_one");
    strcpy(original.cards[0].frontText, "What is C?");
    strcpy(original.cards[0].backText, "A programming language.");
    
    strcpy(original.cards[1].id, "card_two");
    strcpy(original.cards[1].frontText, "A \"quoted\" string");
    strcpy(original.cards[1].backText, "C:\\test\nNext line\tTab");
    
    FILE *file = fopen(filePath, "wb");
    
    Expect("Open content fixture", file != NULL);
    
    if (file == NULL)
    {
        return;
    }
    
    int written = WriteDeckContent(file, deckName, &original);
    int closed = fclose(file);
    
    Expect(
        "Write deck content",
        written == 1 && closed == 0
    );
    
    if (!written || closed != 0)
    {
        remove(filePath);
        return;
    }
    
    char jsonText[DECK_CONTENT_BUFFER_SIZE];
    
    int loaded = ReadDeckFile(
        filePath,
        jsonText,
        sizeof(jsonText)
    );
    
    Expect("Read deck content", loaded == 1);
    
    if (!loaded)
    {
        remove(filePath);
        return;
    }
    
    size_t length = strlen(jsonText);
    
    Expect(
        "Root JSON delimiters",
        length >= 3 &&
        jsonText[0] == '{' &&
        jsonText[length - 2] == '}' &&
        jsonText[length - 1] == '\n'
    );
    
    char restoredName[128];
    
    Expect(
        "Restore deck name",
        ExtractDeckName(
            jsonText,
            restoredName,
            sizeof(restoredName)
        ) &&
        strcmp(restoredName, deckName) == 0
    );
    
    Expect(
        "Restore card count",
        CountDeckCards(jsonText) == (int)original.cardCount
    );
    
    for (size_t i = 0; i < original.cardCount; i++)
    {
        Flashcard restored = {0};
        const Flashcard *source = &original.cards[i];
        
        int extracted = ExtractCardFields(
            jsonText,
            i,
            restored.id,
            sizeof(restored.id),
            restored.frontText,
            sizeof(restored.frontText),
            restored.backText,
            sizeof(restored.backText)
        );
        
        char testName[64];
        
        snprintf(
            testName,
            sizeof(testName),
            "Restore card %zu content",
            i + 1
        );
        
        Expect(
            testName,
            extracted &&
            strcmp(restored.id, source->id) == 0 &&
            strcmp(restored.frontText, source->frontText) == 0 &&
            strcmp(restored.backText, source->backText) == 0
        );
    }
    
    Expect(
        "Remove content fixture",
        remove(filePath) == 0
    );
}

int main(void)
{
    const char *filePath = "tests/read_file_fixture.tmp";
    
    FILE *file = fopen(filePath, "wb");
    
    if (file == NULL)
    {
        printf("ERROR: Could not create test fixture.\n");
        return 1;
    }
    
    int writeResult = fputs("1234567", file);
    int closeResult = fclose(file);
    
    if (writeResult == EOF || closeResult != 0)
    {
        printf("ERROR: Could not write test fixture.\n");
        remove(filePath);
        return 1;
    }
    
    char buffer[8];
    
    int result = ReadDeckFile(
        filePath,
        buffer,
        sizeof(buffer)
    );
    
    Expect(
        "File fits exactly within buffer",
        result == 1 &&
        memcmp(buffer, "1234567", 8) == 0
    );
    
    result = ReadDeckFile(
        filePath,
        buffer,
        sizeof(buffer) - 1
    );
    
    Expect(
        "File exceeds buffer capacity",
        result == 0 &&
        buffer[0] == '\0'
    );
    
    Expect(
        "Remove test fixture",
        remove(filePath) == 0
    );
    
    TestDeckContentRoundTrip();
    TestProgressRoundTrip();
    TestOrphanedProgress();
    TestTransactionalSave();
    TestProgressTemporaryPath();
    
    printf("\n--- TEST SUMMARY ---\n");
    printf("Passed: %d\n", testsPassed);
    printf("Failed: %d\n", testsFailed);
    
    return testsFailed == 0 ? 0 : 1;
}