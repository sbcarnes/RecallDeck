CC = gcc

# Libraries to include
LIBS = -lgdi32 -lcomdlg32

# Prevent terminal window also opening
CFLAGS = -Wl,-subsystem,windows -mwindows -Wall -Wextra -Wpedantic

# Main source file
SRC = src/deckMain.c src/app.c src/deck_io.c

BUILD_DIR = build
BIN_DIR = bin

WINDRES = windres

OBJ = $(SRC:src/%.c=$(BUILD_DIR)/%.o)

# Output executable
BIN = $(BIN_DIR)/RecallDeck.exe

# Default target
all: $(BIN)

# Link object files into the exe
$(BIN): $(OBJ)
	@if not exist $(BIN_DIR) mkdir $(BIN_DIR)
	$(CC) $(OBJ) -o $@ $(CFLAGS) $(LIBS)

# Compile .c file into .o files
$(BUILD_DIR)/%.o: src/%.c
	@if not exist $(BUILD_DIR) mkdir $(BUILD_DIR)
	$(CC) -c $< -o $@ $(CFLAGS)

# Clean up build artifacts
clean:
	-if exist $(BUILD_DIR) rmdir /s /q $(BUILD_DIR)
	-if exist $(BIN_DIR) rmdir /s /q $(BIN_DIR)

# Build and run standalone persistence tests
.PHONY: test
test:
	$(CC) -Wall -Wextra -Wpedantic -Isrc tests/read_file_test.c src/deck_io.c -o tests/read_file_test.exe
	./tests/read_file_test.exe

# Remove standalone test artifacts
.PHONY: test-clean
test-clean:
	@if exist tests\*.exe del /Q tests\*.exe