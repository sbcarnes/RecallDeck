#ifndef DECK_IO_H
#define DECK_IO_H

#include <stddef.h>
#include <stdio.h>

#include "deck.h"

#define DECK_CONTENT_BUFFER_SIZE (64 * 1024)

/* =========================================================
   Deck loading
   ========================================================= */

int ReadDeckFile(
    const char *filePath,
    char *buffer,
    size_t bufferSize
);

int ExtractDeckName(
    const char *jsonText,
    char *nameBuffer,
    size_t nameBufferSize
);

int CountDeckCards(
    const char *jsonText
);

int ExtractCardFields(
    const char *jsonText,
    size_t cardIndex,
    char *idBuffer,
    size_t idBufferSize,
    char *frontBuffer,
    size_t frontBufferSize,
    char *backBuffer,
    size_t backBufferSize
);

/* =========================================================
   Progress persistence
   ========================================================= */

int WriteDeckContent(
    FILE *file,
    const char *deckName,
    const Deck *deck
);

int BuildProgressTemporaryPath(
    const char *filePath,
    char *temporaryPath,
    size_t temporaryPathSize
);

int SaveDeckProgress(
    const char *filePath,
    const Deck *deck
);

int LoadDeckProgress(
    const char *filePath,
    Deck *deck
);

#endif
