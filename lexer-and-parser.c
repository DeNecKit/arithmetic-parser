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
    TOKEN_ASSIGNMENT,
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

typedef struct {
    Token *arr;
    size_t count;
} TokensView;

typedef struct NodeExpression NodeExpression;
typedef struct NodeTerm NodeTerm;

typedef struct {
    enum {
        FACTOR_NUMBER,
        FACTOR_IDENTIFIER,
        FACTOR_EXPRESSION,
    } type;
    union {
        const Token *number;
        const Token *identifier;
        const NodeExpression *expression;
    } value;
} NodeFactor;

struct NodeTerm {
    enum {
        TERM_MULTIPLICATION,
        TERM_DIVISION,
        TERM_FACTOR,
    } type;
    union {
        struct {
            const NodeTerm *left;
            const NodeFactor *right;
        } multiplication;
        struct {
            const NodeTerm *left;
            const NodeFactor *right;
        } division;
        NodeFactor *factor;
    } value;
};

struct NodeExpression {
    enum {
        EXPRESSION_ADDITION,
        EXPRESSION_SUBTRACTION,
        EXPRESSION_TERM,
    } type;
    union {
        struct {
            const NodeExpression *left;
            const NodeTerm *right;
        } addition;
        struct {
            const NodeExpression *left;
            const NodeTerm *right;
        } subtraction;
        NodeTerm *term;
    } value;
};

typedef struct {
    const Token *identifier;
    const NodeExpression *expression;
} NodeAssignment;

typedef struct {
    enum {
        STATEMENT_EXPRESSION,
        STATEMENT_ASSIGNMENT,
    } type;
    union {
        NodeExpression *expression;
        NodeAssignment *assignment;
    } value;
} NodeStatement;

typedef struct NodeProgram {
    NodeStatement statement;
    struct NodeProgram *next;
} NodeProgram;

const char *token_type_to_cstr(TokenType token_type)
{
    switch (token_type) {
        case TOKEN_IDENTIFIER:  return "TOKEN_IDENTIFIER";
        case TOKEN_NUMBER:      return "TOKEN_NUMBER";
        case TOKEN_ASSIGNMENT:  return "TOKEN_ASSIGNMENT";
        case TOKEN_ADD:         return "TOKEN_ADD";
        case TOKEN_SUB:         return "TOKEN_SUB";
        case TOKEN_MUL:         return "TOKEN_MUL";
        case TOKEN_DIV:         return "TOKEN_DIV";
        case TOKEN_LPAREN:      return "TOKEN_LPAREN";
        case TOKEN_RPAREN:      return "TOKEN_RPARE";
        case TOKEN_SEMICOLON:   return "TOKEN_SEMICOLON";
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

Token *tokens_peek(const TokensView *tokens)
{
    if (tokens->count == 0) return NULL;
    return &tokens->arr[0];
}

Token *tokens_chop(TokensView *tokens)
{
    assert(tokens->count > 0);
    Token *token = &tokens->arr[tokens->count];
    tokens->arr++;
    tokens->count--;
    return token;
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
                if (next == '=') token.type = TOKEN_ASSIGNMENT;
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
                        error_at(token, line_buffer, "Illegal token");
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

void print_token(const Token *token)
{
    static char fbuffer[max(MAX_IDENTIFIER_LENGTH, MAX_NUMBER_LENGTH) + 1] = {0};
    memset(fbuffer, 0, sizeof(fbuffer));
    if (token->type == TOKEN_IDENTIFIER) {
        fbuffer[0] = ' ';
        memmove(fbuffer + 1, token->value.identifier, MAX_IDENTIFIER_LENGTH);
    } else if (token->type == TOKEN_NUMBER) {
        sprintf(fbuffer, " %g", token->value.number);
    }
    printf("[%s%s]\n", token_type_to_cstr(token->type), fbuffer);
}

void print_tokens(const Tokens *tokens)
{
    for (size_t i = 0; i < tokens->count; i++) {
        print_token(&tokens->arr[i]);
    }
}

bool expect_token_type(TokensView *tokens, TokenType type, const Token **out_token)
{
    const Token *cur_token = tokens_peek(tokens);
    if (cur_token == NULL || cur_token->type != type) return false;
    tokens_chop(tokens);
    if (out_token != NULL) *out_token = cur_token;
    return true;
}

bool parse_expression(TokensView *tokens, NodeExpression *out_expression);

bool parse_factor(TokensView *tokens, NodeFactor *out_factor)
{
    printf("Parsing factor ");
    print_token(tokens_peek(tokens));
    if (expect_token_type(tokens, TOKEN_NUMBER, &out_factor->value.number)) {
        out_factor->type = FACTOR_NUMBER;
        return true;
    }

    if (expect_token_type(tokens, TOKEN_IDENTIFIER, &out_factor->value.identifier)) {
        out_factor->type = FACTOR_IDENTIFIER;
        return true;
    }

    if (!expect_token_type(tokens, TOKEN_LPAREN, NULL)) return false;
    NodeExpression expression = {0};
    if (!parse_expression(tokens, &expression)) return false;
    if (!expect_token_type(tokens, TOKEN_RPAREN, NULL)) return false;

    NodeExpression *expression_mem = malloc(sizeof(expression));
    *expression_mem = expression;
    out_factor->type = FACTOR_EXPRESSION;
    out_factor->value.expression = expression_mem;
    return true;
}

bool parse_term(TokensView *tokens, NodeTerm *out_term)
{
    printf("Parsing term ");
    print_token(tokens_peek(tokens));
    NodeFactor factor = {0};
    if (parse_factor(tokens, &factor)) {
        NodeFactor *factor_mem = malloc(sizeof(factor));
        *factor_mem = factor;
        out_term->type = TERM_FACTOR;
        out_term->value.factor = factor_mem;
        return true;
    }

    NodeTerm term = {0};
    if (!parse_term(tokens, &term)) return false;

    if (expect_token_type(tokens, TOKEN_MUL, NULL)) {
        if (!parse_factor(tokens, &factor)) return false;

        NodeTerm *term_mem = malloc(sizeof(term));
        *term_mem = term;
        NodeFactor *factor_mem = malloc(sizeof(factor));
        *factor_mem = factor;

        out_term->value.multiplication.left = term_mem;
        out_term->value.multiplication.right = factor_mem;
        out_term->type = TERM_MULTIPLICATION;
        return true;
    }

    if (expect_token_type(tokens, TOKEN_DIV, NULL)) {
        if (!parse_factor(tokens, &factor)) return false;

        NodeTerm *term_mem = malloc(sizeof(term));
        *term_mem = term;
        NodeFactor *factor_mem = malloc(sizeof(factor));
        *factor_mem = factor;

        out_term->value.division.left = term_mem;
        out_term->value.division.right = factor_mem;
        out_term->type = TERM_DIVISION;
        return true;
    }

    return false;
}

bool parse_expression(TokensView *tokens, NodeExpression *out_expression)
{
    printf("Parsing expression ");
    print_token(tokens_peek(tokens));
    NodeTerm term = {0};
    if (parse_term(tokens, &term)) {
        NodeTerm *term_mem = malloc(sizeof(term));
        *term_mem = term;
        out_expression->type = EXPRESSION_TERM;
        out_expression->value.term = term_mem;
        return true;
    }

    NodeExpression expression = {0};
    if (!parse_expression(tokens, &expression)) return false;

    if (expect_token_type(tokens, TOKEN_ADD, NULL)) {
        if (!parse_term(tokens, &term)) return false;

        NodeExpression *expression_mem = malloc(sizeof(expression));
        *expression_mem = expression;
        NodeTerm *term_mem = malloc(sizeof(term));
        *term_mem = term;

        out_expression->value.addition.left = expression_mem;
        out_expression->value.addition.right = term_mem;
        out_expression->type = EXPRESSION_ADDITION;
        return true;
    }

    if (expect_token_type(tokens, TOKEN_SUB, NULL)) {
        if (!parse_term(tokens, &term)) return false;

        NodeExpression *expression_mem = malloc(sizeof(expression));
        *expression_mem = expression;
        NodeTerm *term_mem = malloc(sizeof(term));
        *term_mem = term;

        out_expression->value.addition.left = expression_mem;
        out_expression->value.addition.right = term_mem;
        out_expression->type = EXPRESSION_SUBTRACTION;
        return true;
    }

    return false;
}

bool parse_assignment(TokensView *tokens, NodeAssignment *out_assignment)
{
    printf("Parsing assignment ");
    print_token(tokens_peek(tokens));
    if (!expect_token_type(tokens, TOKEN_IDENTIFIER, &out_assignment->identifier)) return false;
    if (!expect_token_type(tokens, TOKEN_ASSIGNMENT, NULL)) return false;

    NodeExpression expression = {0};
    if (!parse_expression(tokens, &expression)) return false;
    if (!expect_token_type(tokens, TOKEN_SEMICOLON, NULL)) return false;

    NodeExpression *expression_mem = malloc(sizeof(expression));
    *expression_mem = expression;
    out_assignment->expression = expression_mem;
    return true;
}

bool parse_statement(TokensView *tokens, NodeStatement *out_statement)
{
    printf("Parsing statement ");
    print_token(tokens_peek(tokens));

    TokensView tokens_copy = *tokens;

    NodeExpression expression = {0};
    if (parse_expression(tokens, &expression) &&
        expect_token_type(tokens, TOKEN_SEMICOLON, NULL)) {
        NodeExpression *expression_mem = malloc(sizeof(expression));
        *expression_mem = expression;
        out_statement->type = STATEMENT_EXPRESSION;
        out_statement->value.expression = expression_mem;
        return true;
    }
    *tokens = tokens_copy;

    NodeAssignment assignment = {0};
    if (parse_assignment(tokens, &assignment)) {
        NodeAssignment *assignment_mem = malloc(sizeof(assignment));
        *assignment_mem = assignment;
        out_statement->type = STATEMENT_ASSIGNMENT;
        out_statement->value.assignment = assignment_mem;
        return true;
    }

    return false;
}

bool parse_program(const Tokens *tokens, NodeProgram **out_program)
{
    TokensView tokens_left;
    tokens_left.arr = tokens->arr;
    tokens_left.count = tokens->count;

    NodeStatement statement = {0};
    while (parse_statement(&tokens_left, &statement)) {
        (*out_program)->statement = statement;

        NodeProgram *next = malloc(sizeof(*next));
        memset(next, 0, sizeof(*next));

        (*out_program)->next = next;
        *out_program = next;
    }

    return tokens_left.count == 0;
}

const char *shift_args(int *argc, char ***argv)
{
    assert(*argc > 0);
    (*argc)--;
    return *((*argv)++);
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

    NodeProgram *program = malloc(sizeof(*program));
    memset(program, 0, sizeof(*program));
    if (parse_program(&tokens, &program)) printf("OK!\n");
    else printf("FAIL!\n");

    fclose(file);
    return 0;
}
