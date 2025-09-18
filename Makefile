.PHONY: test

lexer-and-parser: lexer-and-parser.c Makefile
	gcc lexer-and-parser.c -o lexer-and-parser -Wall -Wextra -Wswitch-enum -Wformat -g

test: lexer-and-parser
	./lexer-and-parser input.txt
