#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <regex.h>

#define MAX_IDENTIFIER_LENGTH 32
#define MAX_NUMBER_LENGTH 32
#define TOKENS_DEFAULT_SIZE 1024

#define max(a, b) ((a) > (b) ? (a) : (b))

#define error(...) \
    do { \
        fprintf(stderr, __VA_ARGS__); \
        exit(1); \
    } while (0);

#define ERR_BUFFER_SIZE 1024
char err_buffer[ERR_BUFFER_SIZE] = {0};

#define error_at(token, line_buffer, ...) \
    do { \
        snprintf(err_buffer, ERR_BUFFER_SIZE, __VA_ARGS__); \
        error("%s:%d:%d: ERROR: %s\n %3d | %s\n     | %*c\n", \
              (token).filename, (token).line, (token).col, \
              err_buffer, (token).line, (line_buffer), \
              (token).col, '^'); \
    } while (0)

typedef struct {
    const char *data;
    size_t size;
} StringView;

typedef enum {
    TOKEN_IDENTIFIER,
    TOKEN_NUMBER,
    TOKEN_ASSIGN,
    TOKEN_ADD,
    TOKEN_SUB,
    TOKEN_MUL,
    TOKEN_DIV,
    TOKEN_LPAREN,
    TOKEN_RPAREN,
    TOKEN_SEMICOLON
} TokenType;

typedef struct {
    TokenType type;
    union {
        double number;
        char identifier[MAX_IDENTIFIER_LENGTH];
    } value;
    const char *filename;
    int line;
    int col;
} Token;

typedef struct {
    Token *arr;
    size_t size;
    size_t count;
} Tokens;

const char *token_type_to_cstr(TokenType token_type)
{
    switch (token_type) {
        case TOKEN_IDENTIFIER: return "TOKEN_IDENTIFIER";
        case TOKEN_NUMBER:     return "TOKEN_NUMBER";
        case TOKEN_ASSIGN:     return "TOKEN_ASSIGN";
        case TOKEN_ADD:        return "TOKEN_ADD";
        case TOKEN_SUB:        return "TOKEN_SUB";
        case TOKEN_MUL:        return "TOKEN_MUL";
        case TOKEN_DIV:        return "TOKEN_DIV";
        case TOKEN_LPAREN:     return "TOKEN_LPAREN";
        case TOKEN_RPAREN:     return "TOKEN_RPARE";
        case TOKEN_SEMICOLON:  return "TOKEN_SEMICOLON";
        default: break;
    }
    assert(false && "Unreachable");
    return NULL;
}

void tokens_reserve(Tokens *tokens, size_t expected_size)
{
    if (tokens->size >= expected_size) return;
    if (tokens->size == 0) tokens->size = TOKENS_DEFAULT_SIZE;
    else tokens->size *= 2;
    tokens->arr = realloc(tokens->arr, tokens->size);
}

void tokens_push(Tokens *tokens, const Token *token)
{
    tokens_reserve(tokens, tokens->count + 1);
    memmove(tokens->arr + tokens->count++, token, sizeof(*token));
}

const char *shift_args(int *argc, char ***argv)
{
    assert(*argc > 0);
    (*argc)--;
    return *((*argv)++);
}

void trim_spaces(const char **buffer)
{
    while (**buffer != '\0' && isspace(**buffer)) (*buffer)++;
}

bool tokenize_number(const char *start, const char **end)
{
    const char *start_copy = start;
    if (*start == '\0') return false;
    if (*start == '-') start++;
    if (*start == '\0') return false;
    bool whole_part = isdigit(*start);
    while (isdigit(*start)) start++;
    if (*start == '\0') return whole_part;
    if (*start == '.') {
        start++;
        if (!whole_part && !isdigit(*start)) return false;
        while (isdigit(*start)) start++;
    }
    if (*start == '\0') {
        *end = start;
        return true;
    }
    if (*start == 'e') {
        start++;
        if (*start == '-') start++;
        if (!isdigit(*start)) return false;
        while (isdigit(*start)) start++;
    }
    *end = start;
    return *end > start_copy;
}

void tokenize_line(StringView line, int line_number, const char *filename, Tokens *out_tokens)
{
    assert(out_tokens != NULL);

    char line_buffer[line.size + 1];
    memmove(line_buffer, line.data, line.size);
    line_buffer[line.size] = '\0';

    const char *cur = line_buffer;
    char c;
    Token token = {0};
    token.filename = filename;
    token.line = line_number;
    while (trim_spaces(&cur), (c = *cur) != '\0') {
        memset(&token.value, 0, sizeof(token.value));
        token.col = cur - line_buffer + 1;
        // printf("Lexing |%c|\n", c);
        switch (c) {
            case '+': token.type = TOKEN_ADD;       cur++; break;
            case '-': token.type = TOKEN_SUB;       cur++; break;
            case '*': token.type = TOKEN_MUL;       cur++; break;
            case '/': token.type = TOKEN_DIV;       cur++; break;
            case '(': token.type = TOKEN_LPAREN;    cur++; break;
            case ')': token.type = TOKEN_RPAREN;    cur++; break;
            case ';': token.type = TOKEN_SEMICOLON; cur++; break;
            case ':':
                char next = *(cur + 1);
                if (next == '=') token.type = TOKEN_ASSIGN;
                else error_at(token, line_buffer,
                              "Only assignment token (`:=`) can start with `:`");
                cur += 2;
                break;
            default:
                if (isalpha(c) || c == '_') {
                    int count = 0;
                    memset(token.value.identifier, 0, sizeof(token.value.identifier));
                    do {
                        if (count >= MAX_IDENTIFIER_LENGTH - 1)
                            error_at(token, line_buffer, "Max identifier length reached");
                        token.value.identifier[count++] = c;
                        c = *(++cur);
                    } while (isalpha(c) || isdigit(c) || c == '_');
                    token.type = TOKEN_IDENTIFIER;
                } else {
                    const char *end_ptr;
                    if (!tokenize_number(cur, &end_ptr))
                        error_at(token, line_buffer, "Unknown syntax");
                    errno = 0;
                    char *end_ptr2;
                    double num = strtod(cur, &end_ptr2);
                    if (errno != 0 || end_ptr2 == cur || end_ptr2 != end_ptr)
                        error_at(token, line_buffer, "Failed to parse number");
                    token.type = TOKEN_NUMBER;
                    token.value.number = num;
                    cur = end_ptr + 1;
                }
                break;
        }
        tokens_push(out_tokens, &token);
    }
}

void tokenize(const char *buffer, const char *filename, Tokens *out_tokens)
{
    assert(out_tokens != NULL);

    int line_number = 1;
    while (true) {
        const char *next = strchr(buffer, '\n');

        StringView line;
        line.data = buffer;
        line.size = next - buffer;
        if (next == NULL) line.size = 0;

        tokenize_line(line, line_number++, filename, out_tokens);

        if (next == NULL) return;
        buffer = next + 1;
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) error("No input provided\n");

    shift_args(&argc, &argv);
    const char *filename = shift_args(&argc, &argv);
    FILE *file = fopen(filename, "r");
    if (file == NULL) error("Failed to open file `%s`: %s\n",
                            filename, strerror(errno));

    if (fseek(file, 0, SEEK_END) != 0) {
        error("Failed to read file `%s`: %s\n",
              filename, strerror(errno));
    }
    size_t file_size = (size_t)ftell(file);
    if (fseek(file, 0, SEEK_SET) != 0) {
        error("Failed to read file `%s`: %s\n",
              filename, strerror(errno));
    }

    char *buffer = malloc(file_size + 1);
    memset(buffer, 0, file_size + 1);
    if (buffer == NULL) error("Out of memory\n");

    if (fread(buffer, 1, file_size, file) != file_size) {
        error("Failed to read file `%s`: %s\n",
              filename, strerror(errno));
    }

    Tokens tokens = {0};
    tokenize(buffer, filename, &tokens);

    char fbuffer[max(MAX_IDENTIFIER_LENGTH, MAX_NUMBER_LENGTH) + 1] = {0};
    for (size_t i = 0; i < tokens.count; i++) {
        Token token = tokens.arr[i];
        memset(fbuffer, 0, sizeof(fbuffer));
        if (token.type == TOKEN_IDENTIFIER) {
            fbuffer[0] = ' ';
            memmove(fbuffer + 1, token.value.identifier, MAX_IDENTIFIER_LENGTH);
        } else if (token.type == TOKEN_NUMBER) {
            sprintf(fbuffer, " %g", token.value.number);
        }
        printf("[%s%s]\n", token_type_to_cstr(token.type), fbuffer);
    }

    fclose(file);
    return 0;
}
