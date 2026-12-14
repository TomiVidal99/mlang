CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2 -Iinclude -Ivendor
LDFLAGS =

TARGET = build/mlang
TEST_TOKENIZER = build/test_tokenizer
TEST_PARSER = build/test_parser
TEST_VISITOR = build/test_visitor
TEST_WORKSPACE = build/test_workspace

SRCS = $(wildcard src/*.c) $(wildcard vendor/*.c)
OBJS = $(patsubst %.c, build/%.o, $(SRCS))
LIB_OBJS = $(filter-out build/src/main.o, $(OBJS))

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

$(TEST_TOKENIZER): tests/test_tokenizer.c $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_tokenizer.c $(LIB_OBJS) -o $@ $(LDFLAGS)

$(TEST_PARSER): tests/test_parser.c $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_parser.c $(LIB_OBJS) -o $@ $(LDFLAGS)

$(TEST_VISITOR): tests/test_visitor.c $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_visitor.c $(LIB_OBJS) -o $@ $(LDFLAGS)

$(TEST_WORKSPACE): tests/test_workspace.c $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_workspace.c $(LIB_OBJS) -o $@ $(LDFLAGS)

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

test: $(TARGET) $(TEST_TOKENIZER) $(TEST_PARSER) $(TEST_VISITOR) $(TEST_WORKSPACE)
	python3 tests/run_tests.py

clean:
	rm -rf build

.PHONY: all test clean
