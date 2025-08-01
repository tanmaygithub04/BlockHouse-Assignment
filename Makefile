# High-Performance Market Data Reconstruction Engine
# Optimized Makefile for MBO to MBP-10 conversion

# Compiler configuration
CXX = g++
CXXFLAGS_BASE = -std=c++17 -Wall -Wextra -pedantic
CXXFLAGS_RELEASE = -O3 -march=native -ffast-math -funroll-loops -flto -fomit-frame-pointer -DNDEBUG
CXXFLAGS_DEBUG = -g -O0 -DDEBUG -fsanitize=address

# Build targets
TARGET = reconstruction_blockhouse
SOURCES = src/main.cpp src/orderbook.cpp
HEADERS = src/orderbook.h
OBJECTS = $(SOURCES:.cpp=.o)

# Default: optimized release build
all: $(TARGET)

# Release build (default)
$(TARGET): $(OBJECTS)
	@echo "🔗 Linking optimized executable..."
	$(CXX) $(CXXFLAGS_BASE) $(CXXFLAGS_RELEASE) -o $(TARGET) $(OBJECTS)
	@echo "✅ Build complete: $(TARGET)"

# Compile source files
%.o: %.cpp $(HEADERS)
	@echo "🔨 Compiling $<..."
	$(CXX) $(CXXFLAGS_BASE) $(CXXFLAGS_RELEASE) -c $< -o $@

# Debug build with sanitizers
debug: CXXFLAGS_RELEASE = $(CXXFLAGS_DEBUG)
debug: clean $(TARGET)
	@echo "🐛 Debug build with AddressSanitizer enabled"

# Clean all build artifacts
clean:
	@echo "🧹 Cleaning build artifacts..."
	rm -f $(TARGET) $(OBJECTS) mbp.csv
	@echo "✨ Clean complete"

# Run with sample data
run: $(TARGET)
	@echo "🚀 Running market data reconstruction..."
	./$(TARGET) data/mbo.csv

# Quick test build and run
test: clean $(TARGET) run

# Phony targets
.PHONY: all clean debug run test