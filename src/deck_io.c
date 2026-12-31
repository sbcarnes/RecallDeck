#include "deck_io.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif

/* =========================================================
   Private: JSON parsing helpers
   ========================================================= */

static const char *FindMatchingBrace(
    const char *objectStart
)
{
    if (objectStart == NULL || *objectStart != '{')
    {
        return NULL;
    }
    
    int depth = 0;
    int insideString = 0;
    int escaped = 0;
    
    const char *cursor = objectStart;
    
    while (*cursor != '\0')
    {
        char current = *cursor;
        
        if (insideString)
        {
            if (escaped)
            {
                escaped = 0;
            }
            else if (current == '\\')
            {
                escaped = 1;
            }
            else if (current == '"')
            {
                insideString = 0;
            }
        }
        else
        {
            if (current == '"')
            {
                insideString = 1;
            }
            else if (current == '{')
            {
                depth++;
                
            }
            else if (current == '}')
            {
                depth--;
                
                if (depth == 0)
                {
                    return cursor;
                }
            }
        }
        
        cursor++;
    }
    
    return NULL;
}

static int ExtractJsonStringField(
    const char *objectStart,
    const char *objectEnd,
    const char *fieldName,
    char *buffer,
    size_t bufferSize
)
{
    if (objectStart == NULL ||
        objectEnd == NULL ||
        fieldName == NULL ||
        buffer == NULL ||
        bufferSize == 0 ||
        objectEnd <= objectStart)
    {
        return 0;
    }
    
    size_t fieldNameLength = strlen(fieldName);
    
    const char *cursor = objectStart + 1;
    
    while (cursor < objectEnd)
    {
        // Skip whitespace and commas
        // between fields
        
        while (cursor < objectEnd &&
                (isspace((unsigned char)*cursor) ||
                 *cursor == ','))
        {
            cursor++;
        }
        
        if (cursor >= objectEnd)
        {
            break;
        }
        
        // Each field must begin with a quoted key
        // under current schema for RecallDeck
        if (*cursor != '"')
        {
            return 0;
        }
        
        cursor++;
        
        const char *keyStart = cursor;
        
        int escaped = 0;
        
        // Find key closing quote
        while (cursor < objectEnd)
        {
            if (escaped)
            {
                escaped = 0;
            }
            else if (*cursor == '\\')
            {
                escaped = 1;
            }
            else if (*cursor == '"')
            {
                break;
            }
            
            cursor++;
        }
        
        if (cursor >= objectEnd)
        {
            return 0;
        }
        
        const char *keyEnd = cursor;
        
        cursor++;
        
        while (cursor < objectEnd &&
               isspace((unsigned char)*cursor))
        {
            cursor++;
        }
        
        if (cursor >= objectEnd || *cursor != ':')
        {
            return 0;
        }
        
        cursor++;
        
        while (cursor < objectEnd && isspace((unsigned char)*cursor))
        {
            cursor++;
        }
        
        int isRequestedField =
            (size_t)(keyEnd - keyStart) == fieldNameLength &&
            strncmp(keyStart, fieldName, fieldNameLength) == 0;
        
        if (cursor >= objectEnd)
        {
            return 0;
        }
        
        // Handle non-string field values
        if (*cursor != '"')
        {
            // The requested field must be a string
            // Other fields may be unsigned integers
            if (isRequestedField ||
                !isdigit((unsigned char)*cursor))
            {
                return 0;
            }
            
            // Skip the unrelated numerical value
            while (cursor < objectEnd &&
                   isdigit((unsigned char)*cursor))
            {
                cursor++;
            }
            
            // Skip trailing whitespace
            while (cursor < objectEnd &&
                   isspace((unsigned char)*cursor))
            {
                cursor++;
            }
            
            // Expect a field separator or object end
            if (cursor < objectEnd && *cursor != ',')
            {
                return 0;
            }
            
            continue;
        }
        
        cursor++;
        
        size_t charactersWritten = 0;
        escaped = 0;
        
        // Walk through the string value
        while (cursor < objectEnd)
        {
            char current = *cursor;
            
            cursor++;
            
            if (escaped)
            {
                char decoded;
                
                switch (current)
                {
                    case '"':
                        decoded = '"';
                    break;
                    
                    case '\\':
                        decoded = '\\';
                    break;
                    
                    case '/':
                        decoded = '/';
                    break;
                    
                    case 'n':
                        decoded = '\n';
                    break;
                    
                    case 'r':
                        decoded = '\r';
                    break;
                    
                    case 't':
                        decoded = '\t';
                    break;
                    
                    case 'b':
                        decoded = '\b';
                    break;
                    
                    case 'f':
                        decoded = '\f';
                    break;
                    
                    default:
                        // Unicode \uXXXX escapes
                        // not currently supported
                        // by this parser
                        if (isRequestedField)
                        {
                            return 0;
                        }
                        
                        decoded = current;
                    break;
                }
                
                if (isRequestedField)
                {
                    if (charactersWritten + 1 >= bufferSize)
                    {
                        return 0;
                    }
                    
                    buffer[charactersWritten] = decoded;
                    
                    charactersWritten++;
                }
                
                escaped = 0;
            }
            else if (current == '\\')
            {
                escaped = 1;
            }
            else if (current == '"')
            {
                // End of field's value
                if (isRequestedField)
                {
                    buffer[charactersWritten] = '\0';
                    
                    return 1;
                }
                break;
            }
            else if (isRequestedField)
            {
                if (charactersWritten + 1 >= bufferSize)
                {
                    return 0;
                }
                
                buffer[charactersWritten] = current;
                
                charactersWritten++;
            }
        }
        
        if (escaped)
        {
            return 0;
        }
    }
    
    // Requested field not found in this object
    return 0;
}

static int ExtractJsonUnsignedField(
    const char *objectStart,
    const char *objectEnd,
    const char *fieldName,
    unsigned int *value
)
{
    if (objectStart == NULL ||
        objectEnd == NULL ||
        fieldName == NULL ||
        value == NULL ||
        objectEnd <= objectStart)
    {
        return 0;
    }
    
    size_t fieldNameLength = strlen(fieldName);
    
    const char *cursor = objectStart + 1;
    
    while (cursor < objectEnd)
    {
        // Skip whitespace and commas
        // between object fields
        
        while (cursor < objectEnd &&
                (isspace((unsigned char)*cursor) ||
                 *cursor == ','))
        {
            cursor++;
        }
        
        if (cursor >= objectEnd)
        {
            break;
        }
        
        // RecallDeck expects a quoted key
        if (*cursor != '"')
        {
            return 0;
        }
        
        cursor++;
        
        const char *keyStart = cursor;
        
        while (cursor < objectEnd && *cursor != '"')
        {
            cursor++;
        }
        
        if (cursor >= objectEnd)
        {
            return 0;
        }
        
        const char *keyEnd = cursor;
        
        cursor++;
        
        while (cursor < objectEnd && isspace((unsigned char)*cursor))
        {
            cursor++;
        }
        
        if (cursor >= objectEnd || *cursor != ':')
        {
            return 0;
        }
        
        cursor++;
        
        while (cursor < objectEnd && isspace((unsigned char)*cursor))
        {
            cursor++;
        }
        
        int isRequestedField =
            (size_t)(keyEnd - keyStart) ==
                fieldNameLength &&
            strncmp(
                keyStart,
                fieldName,
                fieldNameLength
            ) == 0;
            
        // If this is the field we want,
        // parse its unsigned int value
        if (isRequestedField)
        {
            if (cursor >= objectEnd || !isdigit((unsigned char)*cursor))
            {
                return 0;
            }
            
            unsigned int result = 0;
            
            while (cursor < objectEnd &&
                   isdigit((unsigned char)*cursor))
            {
                unsigned int digit = (unsigned int)(*cursor - '0');
                
                if (result > (UINT_MAX - digit) / 10)
                {
                    return 0;
                }
                
                result = result * 10 + digit;
                
                cursor++;
            }
            
            *value = result;
            
            return 1;
        }
        
        // This isn't the field we're after
        // Skip it
        
        // For the progress-file schema,
        // values are currently either
        // strings or unsigned integers
        if (cursor < objectEnd && *cursor == '"')
        {
            cursor++;
            
            int escaped = 0;
            
            while (cursor < objectEnd)
            {
                if (escaped)
                {
                    escaped = 0;
                }
                else if (*cursor == '\\')
                {
                    escaped = 1;
                }
                else if (*cursor == '"')
                {
                    cursor++;
                    break;
                }
                
                cursor++;
            }
        }
        else
        {
            while (cursor < objectEnd &&
                   *cursor != ',' &&
                   *cursor != '}')
            {
                cursor++;
            }
        }
    }
    
    return 0;
}

static int WriteJsonString(
    FILE *file,
    const char *text
)
{
    if (file == NULL || text == NULL)
    {
        return 0;
    }
    
    if (fputc('"', file) == EOF)
    {
        return 0;
    }
    
    while (*text != '\0')
    {
        const char *escaped = NULL;
        
        switch (*text)
        {
            case '"': escaped = "\\\""; break;
            case '\\': escaped = "\\\\"; break;
            case '\n': escaped = "\\n"; break;
            case '\r': escaped = "\\r"; break;
            case '\t': escaped = "\\t"; break;
            case '\b': escaped = "\\b"; break;
            case '\f': escaped = "\\f"; break;
        }
        
        if (escaped != NULL)
        {
            if (fputs(escaped, file) == EOF)
            {
                return 0;
            }
        }
        else
        {
            unsigned char character = (unsigned char)*text;
            
            if (character < 0x20 ||
                fputc(character, file) == EOF)
            {
                return 0;
            }
        }
        
        text++;
    }
    
    return fputc('"', file) != EOF;
}

/* =========================================================
   Public: file input
   ========================================================= */

int ReadDeckFile(
    const char *filePath,
    char *buffer,
    size_t bufferSize
)
{
    // Assert buffer access is safe
    if (buffer == NULL || bufferSize == 0)
    {
        return 0;
    }
    
    // Initialize buffer as an empty string
    buffer[0] = '\0';
    
    if (filePath == NULL)
    {
        return 0;
    }
    
    FILE *file = fopen(filePath, "rb");
    
    if (file == NULL)
    {
        return 0;
    }
    
    size_t bytesRead =
        fread(
            buffer, 1,
            bufferSize - 1,
            file
        );
    
    if (ferror(file) != 0)
    {
        fclose(file);
        buffer[0] = '\0';
        return 0;
    }
    
    if (bytesRead == bufferSize - 1)
    {
        if (fgetc(file) != EOF || ferror(file) != 0)
        {
            fclose(file);
            buffer[0] = '\0';
            return 0;
        }
    }
    
    buffer[bytesRead] = '\0';
    
    if (fclose(file) != 0)
    {
        buffer[0] = '\0';
        return 0;
    }
    
    return 1;
}

/* =========================================================
   Public: deck parsing
   ========================================================= */

int ExtractDeckName(
    const char *jsonText,
    char *nameBuffer,
    size_t nameBufferSize
)
{
    if (jsonText == NULL ||
        nameBuffer == NULL ||
        nameBufferSize == 0)
    {
        return 0;
    }
    
    const char *nameKey = strstr(jsonText, "\"name\"");
    
    if(nameKey == NULL)
    {
        return 0;
    }
    
    const char *colon = strchr(nameKey, ':');
    
    if (colon == NULL)
    {
        return 0;
    }
    
    const char *valueStart = colon + 1;
    
    while (*valueStart != '\0' && isspace((unsigned char)*valueStart))
    {
        valueStart++;
    }
    
    if (*valueStart != '"')
    {
        return 0;
    }
    
    valueStart++;
    
    const char *valueEnd = strchr(valueStart, '"');
    
    if (valueEnd == NULL)
    {
        return 0;
    }
    
    size_t nameLength = (size_t)(valueEnd - valueStart);
    
    if (nameLength >= nameBufferSize)
    {
        return 0;
    }
    
    memcpy(nameBuffer, valueStart, nameLength);
    
    nameBuffer[nameLength] = '\0';
    
    return 1;
}

int CountDeckCards(
    const char *jsonText
)
{
    if (jsonText == NULL)
    {
        return -1;
    }
    
    const char *cardsKey = strstr(jsonText, "\"cards\"");
    
    if (cardsKey == NULL)
    {
        return -1;
    }
    
    const char *arrayStart = strchr(cardsKey, '[');
    
    if (arrayStart == NULL)
    {
        return -1;
    }
    
    const char *cursor = arrayStart + 1;
    
    int cardCount = 0;
    
    while (*cursor != '\0')
    {
        // Skip whitespace and commas
        // between card objects
        while(*cursor != '\0' &&
              (isspace((unsigned char)*cursor) ||
               *cursor == ','))
        {
            cursor++;
        }
        
        // Closing ] means the card
        // array is finished
        if (*cursor == ']')
        {
            return cardCount;
        }
        
        // Each array member is expected
        // to be an object
        if (*cursor != '{')
        {
            return -1;
        }
        
        const char *cardEnd = FindMatchingBrace(cursor);
        
        if (cardEnd == NULL)
        {
            return -1;
        }
        
        cardCount++;
        
        cursor = cardEnd + 1;
    }
    
    return -1;
}

int ExtractCardFields(
    const char *jsonText,
    size_t cardIndex,
    char *idBuffer,
    size_t idBufferSize,
    char *frontBuffer,
    size_t frontBufferSize,
    char *backBuffer,
    size_t backBufferSize
)
{
    if (jsonText == NULL)
    {
        return 0;
    }
    
    const char *cardsKey = strstr(jsonText, "\"cards\"");
    
    if (cardsKey == NULL)
    {
        return 0;
    }
    
    const char *arrayStart = strchr(cardsKey, '[');
    
    if (arrayStart == NULL)
    {
        return 0;
    }
    
    const char *cursor = arrayStart + 1;
    
    size_t currentIndex = 0;
    
    while (*cursor != '\0')
    {
        while (*cursor != '\0' &&
               (isspace((unsigned char)*cursor) ||
                *cursor == ','))
        {
            cursor++;
        }
        
        if (*cursor == ']')
        {
            return 0;
        }
        
        if (*cursor != '{')
        {
            return 0;
        }
        
        const char *cardEnd = FindMatchingBrace(cursor);
        
        if (cardEnd == NULL)
        {
            return 0;
        }
        
        if (currentIndex == cardIndex)
        {
    
            if (!ExtractJsonStringField(
                    cursor,
                    cardEnd,
                    "id",
                    idBuffer,
                    idBufferSize))
            {
                return 0;
            }
            
            if (!ExtractJsonStringField(
                    cursor,
                    cardEnd,
                    "front",
                    frontBuffer,
                    frontBufferSize))
            {
                return 0;
            }
            
            if (!ExtractJsonStringField(
                    cursor,
                    cardEnd,
                    "back",
                    backBuffer,
                    backBufferSize))
            {
                return 0;
            }
            
            return 1;
        }
        
        currentIndex++;
        cursor = cardEnd + 1;
    }
    
    return 0;
}

/* =========================================================
   Public: progress persistence
   ========================================================= */

int WriteDeckContent(
    FILE *file,
    const char *deckName,
    const Deck *deck
)
{
    if (file == NULL ||
        deckName == NULL ||
        deck == NULL ||
        deck->cardCount > MAX_CARDS)
    {
        return 0;
    }
    
    if (fputs("{\n    \"name\": ", file) == EOF ||
        !WriteJsonString(file, deckName) ||
        fputs(",\n    \"cards\": [\n", file) == EOF)
    {
        return 0;
    }
    
    for (size_t i = 0; i < deck->cardCount; i++)
    {
        const Flashcard *card = &deck->cards[i];
        
        if (fputs("        {\n", file) == EOF ||
            fputs("            \"id\": ", file) == EOF ||
            !WriteJsonString(file, card->id) ||
            fputs(",\n            \"front\": ", file) == EOF ||
            !WriteJsonString(file, card->frontText) ||
            fputs(",\n            \"back\": ", file) == EOF ||
            !WriteJsonString(file, card->backText))
        {
            return 0;
        }
        
        if (fprintf(
                file,
                "\n        }%s\n",
                i + 1 < deck->cardCount ? "," : ""
            ) < 0)
        {
            return 0;
        }
    }
    
    return fputs("    ]\n}\n", file) != EOF;
}

static int WriteDeckProgress(
    FILE *file,
    const Deck *deck
)
{
    // Existing JSON opening fprintf()
    if (fprintf(
            file,
            "{\n"
            "    \"cards\": [\n"
        ) < 0)
    {
        return 0;
    }
    
    // Existing card serialization loop
    for (size_t i = 0;
         i < deck->cardCount;
         i++)
    {
        const Flashcard *card = &deck->cards[i];
        
        if (fprintf(
                file,
                "        {\n"
                "            \"id\": \"%s\",\n"
                "            \"hits\": %u,\n"
                "            \"misses\": %u,\n"
                "            \"streak\": %u,\n"
                "            \"intervalDays\": %u,\n"
                "            \"dueDate\": \"%s\"\n"
                "        }%s\n",
                card->id,
                card->hits,
                card->misses,
                card->streak,
                card->intervalDays,
                card->dueDate,
                i + 1 < deck->cardCount
                    ? ","
                    : ""
           ) < 0)
        {
            return 0;
        }
    }
    
    // Existing JSON closing fprintf()
    if (fprintf(
            file,
            "    ]\n"
            "}\n"
        ) < 0)
    {
        return 0;
    }
    
    return 1;
}

static FILE *OpenProgressTemporaryFile(
    const char *path
)
{
#ifdef _WIN32
    
    int fd = _open(
        path,
        _O_WRONLY |
        _O_CREAT |
        _O_EXCL |
        _O_BINARY,
        _S_IREAD | _S_IWRITE
    );
    
    if (fd == -1)
    {
        return NULL;
    }
    
    FILE *file = _fdopen(fd, "wb");
    
    if (file == NULL)
    {
        _close(fd);
        remove(path);
    }
    
    return file;
    
#else
    
    return fopen(path, "wbx");

#endif
}

int BuildProgressTemporaryPath(
    const char *filePath,
    char *temporaryPath,
    size_t temporaryPathSize
)
{
    if (filePath == NULL || filePath[0] == '\0' ||
        temporaryPath == NULL || temporaryPathSize == 0)
    {
        return 0;
    }
    
    int length = snprintf(
        temporaryPath,
        temporaryPathSize,
        "%s.tmp",
        filePath
    );
    
    return length >= 0 &&
        (size_t)length < temporaryPathSize;
}

int SaveDeckProgress(
    const char *filePath,
    const Deck *deck
)
{
    if (filePath == NULL ||
        filePath[0] == '\0' ||
        deck == NULL ||
        deck->cardCount > MAX_CARDS)
    {
        return 0;
    }
    
    char temporaryPath[1024];
    
    if (!BuildProgressTemporaryPath(
            filePath,
            temporaryPath,
            sizeof(temporaryPath)))
    {
        return 0;
    }
    
    FILE *file = OpenProgressTemporaryFile(
        temporaryPath
    );
    
    if (file == NULL)
    {
        return 0;
    }
    
    int written = WriteDeckProgress(file, deck);
    int closed = fclose(file);
    
    if (!written || closed != 0)
    {
        remove(temporaryPath);
        return 0;
    }
    
#ifdef _WIN32
    
    if (!MoveFileExA(
            temporaryPath,
            filePath,
            MOVEFILE_REPLACE_EXISTING |
            MOVEFILE_WRITE_THROUGH))

#else
    
    if (rename(temporaryPath, filePath) != 0)

#endif
    {
        remove(temporaryPath);
        return 0;
    }
    
    return 1;
}

int LoadDeckProgress(
    const char *filePath,
    Deck *deck
)
{
    if (filePath == NULL || deck == NULL)
    {
        return 0;
    }
    
    char progressText[8192];
    
    if (!ReadDeckFile(
            filePath,
            progressText,
            sizeof(progressText)))
    {
        return 0;
    }
    
    const char *cardsKey =
        strstr(progressText, "\"cards\"");
    
    if (cardsKey == NULL)
    {
        return 0;
    }
    
    const char *arrayStart =
        strchr(cardsKey, '[');
    
    if (arrayStart == NULL)
    {
        return 0;
    }
    
    const char *cursor = arrayStart + 1;
    
    while (*cursor != '\0')
    {
        while (*cursor != '\0' &&
               (isspace((unsigned char)*cursor) ||
                *cursor == ','))
        {
            cursor++;
        }
        
        if (*cursor == ']')
        {
            return 1;
        }
        
        if (*cursor != '{')
        {
            return 0;
        }
        
        const char *entryEnd = FindMatchingBrace(cursor);
        
        if (entryEnd == NULL)
        {
            return 0;
        }
        
        char progressId[64];
        unsigned int hits;
        unsigned int misses;
        
        unsigned int streak = 0;
        unsigned int intervalDays = 0;
        
        char dueDate[11] = "";
        
        if (!ExtractJsonStringField(
                cursor,
                entryEnd,
                "id",
                progressId,
                sizeof(progressId)))
        {
            return 0;
        }
        
        if (!ExtractJsonUnsignedField(
                cursor,
                entryEnd,
                "hits",
                &hits))
        {
            return 0;
        }
        
        if (!ExtractJsonUnsignedField(
                cursor,
                entryEnd,
                "misses",
                &misses))
        {
            return 0;
        }
        
        ExtractJsonUnsignedField(
            cursor,
            entryEnd,
            "streak",
            &streak
        );
        
        ExtractJsonUnsignedField(
            cursor,
            entryEnd,
            "intervalDays",
            &intervalDays
        );
        
        ExtractJsonStringField(
            cursor,
            entryEnd,
            "dueDate",
            dueDate,
            sizeof(dueDate)
        );
        
        for (size_t i = 0; i < deck->cardCount; i++)
        {
            Flashcard *card = &deck->cards[i];
            
            if (strcmp(card->id, progressId) == 0)
            {
                card->hits = hits;
                card->misses = misses;
                
                card->streak = streak;
                card->intervalDays = intervalDays;
                
                snprintf(
                    card->dueDate,
                    sizeof(card->dueDate),
                    "%s",
                    dueDate
                );
                
                break;
            }
        }
        
        // Progress for removed cards is ignored
        cursor = entryEnd + 1;
    }
    
    return 0;
}
