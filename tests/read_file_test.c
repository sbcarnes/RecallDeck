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
    
    TestProgressRoundTrip();
    
    printf("\n--- TEST SUMMARY ---\n");
    printf("Passed: %d\n", testsPassed);
    printf("Failed: %d\n", testsFailed);
    
    return testsFailed == 0 ? 0 : 1;
}