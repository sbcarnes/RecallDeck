# RecallDeck

A native Win32 spaced-repetition flashcard application written in C.

The project is intended as both a practical study tool and as a
learning environment for custom Win32 controls, drawing, input
handling, persistence, and application state.

## Current Status

RecallDeck is a functional spaced-repetition study application,
with in-application deck editing currently under development.

### Review

- Custom-drawn flashcards with hover, click, and drag interaction.
- Front/back card review.
- Missed / Got It grading.
- Performance-weighted randomized review ordering.
- Retry queue for missed cards.
- Date-based spaced-repetition scheduling.
- Scheduled review and voluntary practice sessions.
- Session completion and restart.
- Progress reset with confirmation.
- Scrollable review diagnostics.

### Deck Management

- External JSON deck loading.
- Local deck library discovery.
- Deck selection through the library or a file dialog.
- Active deck identification.
- Deck metadata previews, including card and due counts.

### Persistence

- Separate JSON files for deck content and review progress.
- Persistent per-card scores, streaks, intervals, and due dates.
- Transactional progress saving.
- Interrupted-save detection and recovery guidance.
- Regression tests for file handling and progress persistence.

### Card Editor (In Development)

- Scrollable card list with selection.
- Card ID, question, and answer fields.
- New card drafting.
- Card ID validation and visual feedback.
- Shared list and scrollbar functionality with the Decks tab.

Card creation, modification, deletion, and content saving
are not yet implemented.

## Building

Requirements:

- Windows
- GCC with Win32 support (MinGW)
- Make

Build the application from the project directory:

```sh
make
```

The executable is generated at `bin/RecallDeck.exe`.

Run the application with `bin` as its working directory.

Deck files are stored in the `decks` directory. The application
currently attempts to load `decks/java_test.json` on startup.

A sample deck structure is provided in `template_deck.json`.

## Testing

Run the standalone persistence regression tests:

```sh
make test
```

Remove generated test executables:

```sh
make test-clean
```

## Next Direction

The immediate development goal is to complete the Card Editor,
allowing users to create, modify, delete, and safely persist
flashcards without manually editing JSON files.

Deck modifications should preserve existing review progress
where appropriate and maintain consistent application state.

## Planned Features

- Complete card editing and deck content persistence.
- In-application deck creation.
- Keyboard-oriented study workflow.
- Card flip animation and interface refinement.
- Search and filtering.
- Import and export.
- Review statistics.
- More advanced spaced-repetition scheduling.