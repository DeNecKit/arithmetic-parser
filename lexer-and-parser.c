#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_IDENTIFIER_LENGTH 32
#define MAX_NUMBER_LENGTH 32
#define TOKENS_DEFAULT_SIZE 1024
#define REGION_DEFAULT_SIZE 4096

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

typedef struct Region {
    void *data;
    size_t size;
    size_t count;
    struct Region *next;
} Region;

typedef struct {
    Region *start;
    Region *end;
} Arena;

typedef struct {
    Region *region;
    size_t count;
} ArenaSnapshot;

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
        NodeExpression *expression;
    } value;
} NodeFactor;

typedef struct NodeTermTail {
    enum { TERM_TAIL_MUL, TERM_TAIL_DIV, } type;
    const Token *op;
    NodeFactor *rhs;
    struct NodeTermTail *tail;
} NodeTermTail;

struct NodeTerm {
    NodeFactor *lhs;
    NodeTermTail* tail;
};

typedef struct NodeExpressionTail {
    enum { EXPRESSION_TAIL_ADD, EXPRESSION_TAIL_SUB, } type;
    const Token *op;
    NodeTerm *rhs;
    struct NodeExpressionTail *tail;
} NodeExpressionTail;

struct NodeExpression {
    NodeTerm *lhs;
    NodeExpressionTail *tail;
};

typedef struct {
    enum {
        STATEMENT_NULL,
        STATEMENT_EXPRESSION,
        STATEMENT_ASSIGNMENT,
    } type;
    union {
        NodeExpression *expression;
        struct {
            const Token *identifier;
            NodeExpression *expression;
        } assignment;
    } value;
} NodeStatement;

typedef struct NodeProgram {
    NodeStatement statement;
    const struct NodeProgram *tail;
} NodeProgram;

typedef struct {
    TokensView tokens;
    Arena arena;
} Parser;

typedef struct {
    TokensView tokens;
    ArenaSnapshot arena_snapshot;
} ParserSnapshot;

Region *region_new(size_t size)
{
    size_t region_size = max(size + sizeof(Region), REGION_DEFAULT_SIZE);
    Region *region = malloc(region_size);
    *region = (Region){
        .data = region + sizeof(*region),
        .size = region_size
    };
    assert(region->count == 0);
    assert(region->next == NULL);
    return region;
}

void *arena_alloc(Arena *arena, size_t size)
{
    if (arena->end == NULL) {
        assert(arena->start == NULL);
        arena->end = region_new(size);
        arena->start = arena->end;
    } else if (arena->end->count + size > arena->end->size) {
        assert(arena->end->next == NULL);
        arena->end->next = region_new(size);
        arena->end = arena->end->next;
    }

    void *result = (char*)arena->end->data + arena->end->count;
    arena->end->count += size;
    return result;
}

void arena_make_snapshot(const Arena *arena, ArenaSnapshot *out_snapshot)
{
    assert(out_snapshot != NULL);
    ArenaSnapshot snapshot = {0};
    if (arena->end != NULL) {
        snapshot.region = arena->end;
        snapshot.count = arena->end->count;
    }
    *out_snapshot = snapshot;
}

void regions_reset(Region *start)
{
    for (Region *region = start; region != NULL; region = region->next) {
        region->count = 0;
    }
}

void arena_reset(Arena *arena)
{
    regions_reset(arena->start);
    arena->end = arena->start;
}

void arena_rewind(Arena *arena, const ArenaSnapshot *snapshot)
{
    if (snapshot->region == NULL) arena_reset(arena);
    else {
        arena->end = snapshot->region;
        arena->end->count = snapshot->count;
        regions_reset(arena->end->next);
    }
}

void parser_make_snapshot(const Parser *parser, ParserSnapshot *out_snapshot)
{
    assert(out_snapshot != NULL);
    arena_make_snapshot(&parser->arena, &out_snapshot->arena_snapshot);
    out_snapshot->tokens = parser->tokens;
}

void parser_rewind(Parser *parser, const ParserSnapshot *snapshot)
{
    arena_rewind(&parser->arena, &snapshot->arena_snapshot);
    parser->tokens = snapshot->tokens;
}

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
        case TOKEN_RPAREN:      return "TOKEN_RPAREN";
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
    tokens->arr = realloc(tokens->arr, tokens->size * sizeof(Token));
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
    assert(end != NULL);
    const char *start_copy = start;
    if (*start == '\0') return false;
    if (*start == '-') start++;
    if (*start == '\0') return false;
    bool whole_part = isdigit(*start);
    while (isdigit(*start)) start++;
    if (*start == '\0') {
        *end = start;
        return *end > start_copy && whole_part;
    }
    if (*start == '.') {
        start++;
        if (!whole_part && !isdigit(*start)) return false;
        while (isdigit(*start)) start++;
    }
    if (*start == '\0') {
        *end = start;
        return *end > start_copy;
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
            case '-': {
                char next = *(cur + 1);
                if (isdigit(next) || next == '.') goto number;
                token.type = TOKEN_SUB;       cur++; break;
            }
            case '*': token.type = TOKEN_MUL;       cur++; break;
            case '/': token.type = TOKEN_DIV;       cur++; break;
            case '(': token.type = TOKEN_LPAREN;    cur++; break;
            case ')': token.type = TOKEN_RPAREN;    cur++; break;
            case ';': token.type = TOKEN_SEMICOLON; cur++; break;
            case ':': {
                char next = *(cur + 1);
                if (next == '=') token.type = TOKEN_ASSIGNMENT;
                else error_at(token, line_buffer,
                              "Only assignment token (`:=`) can start with `:`");
                cur += 2;
                break;
            }
            default:
number:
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
                    cur = end_ptr;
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
    putchar('\n');
}

bool expect_token_type(TokensView *tokens, TokenType type, const Token **out_token)
{
    const Token *cur_token = tokens_peek(tokens);
    if (cur_token == NULL || cur_token->type != type) return false;
    tokens_chop(tokens);
    if (out_token != NULL) *out_token = cur_token;
    return true;
}

bool parse_expression(Parser *parser, NodeExpression *out_expression);

bool parse_factor(Parser *parser, NodeFactor *out_factor)
{
    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    if (expect_token_type(&parser->tokens, TOKEN_NUMBER, &out_factor->value.number)) {
        out_factor->type = FACTOR_NUMBER;
        return true;
    }

    if (expect_token_type(&parser->tokens, TOKEN_IDENTIFIER, &out_factor->value.identifier)) {
        out_factor->type = FACTOR_IDENTIFIER;
        return true;
    }

    if (!expect_token_type(&parser->tokens, TOKEN_LPAREN, NULL)) return false;
    NodeExpression expression = {0};
    if (!parse_expression(parser, &expression)) goto fail;
    if (!expect_token_type(&parser->tokens, TOKEN_RPAREN, NULL)) goto fail;

    out_factor->type = FACTOR_EXPRESSION;
    out_factor->value.expression = arena_alloc(&parser->arena, sizeof(expression));
    *out_factor->value.expression = expression;
    return true;

fail:
    parser_rewind(parser, &snapshot);
    return false;
}

bool parse_term_tail(Parser *parser, NodeTermTail *out_term_tail)
{
    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    if (!expect_token_type(&parser->tokens, TOKEN_MUL, &out_term_tail->op) &&
        !expect_token_type(&parser->tokens, TOKEN_DIV, &out_term_tail->op)) return false;

    out_term_tail->type = out_term_tail->op->type == TOKEN_MUL ? TERM_TAIL_MUL : TERM_TAIL_DIV;

    NodeFactor factor = {0};
    if (!parse_factor(parser, &factor)) goto fail;

    out_term_tail->rhs = arena_alloc(&parser->arena, sizeof(factor));
    *out_term_tail->rhs = factor;

    ParserSnapshot snapshot2 = {0};
    parser_make_snapshot(parser, &snapshot2);

    NodeTermTail tail = {0};
    if (parse_term_tail(parser, &tail)) {
        out_term_tail->tail = arena_alloc(&parser->arena, sizeof(tail));
        *out_term_tail->tail = tail;
    } else parser_rewind(parser, &snapshot2);

    return true;

fail:
    parser_rewind(parser, &snapshot);
    return false;
}

bool parse_term(Parser *parser, NodeTerm *out_term)
{
    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    NodeFactor factor = {0};
    if (!parse_factor(parser, &factor)) goto fail;

    out_term->lhs = arena_alloc(&parser->arena, sizeof(factor));
    *out_term->lhs = factor;

    ParserSnapshot snapshot2 = {0};
    parser_make_snapshot(parser, &snapshot2);

    NodeTermTail tail = {0};
    if (parse_term_tail(parser, &tail)) {
        out_term->tail = arena_alloc(&parser->arena, sizeof(tail));
        *out_term->tail = tail;
    } else parser_rewind(parser, &snapshot2);

    return true;

fail:
    parser_rewind(parser, &snapshot);
    return false;
}

bool parse_expression_tail(Parser *parser, NodeExpressionTail *out_expression_tail)
{
    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    if (!expect_token_type(&parser->tokens, TOKEN_ADD, &out_expression_tail->op) &&
        !expect_token_type(&parser->tokens, TOKEN_SUB, &out_expression_tail->op)) return false;

    out_expression_tail->type = out_expression_tail->op->type == TOKEN_ADD ?
        EXPRESSION_TAIL_ADD : EXPRESSION_TAIL_SUB;

    NodeTerm term = {0};
    if (!parse_term(parser, &term)) goto fail;

    out_expression_tail->rhs = arena_alloc(&parser->arena, sizeof(term));
    *out_expression_tail->rhs = term;

    ParserSnapshot snapshot2 = {0};
    parser_make_snapshot(parser, &snapshot2);

    NodeExpressionTail tail = {0};
    if (parse_expression_tail(parser, &tail)) {
        out_expression_tail->tail = arena_alloc(&parser->arena, sizeof(tail));
        *out_expression_tail->tail = tail;
    } else parser_rewind(parser, &snapshot2);

    return true;

fail:
    parser_rewind(parser, &snapshot);
    return false;
}

bool parse_expression(Parser *parser, NodeExpression *out_expression)
{
    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    NodeTerm term = {0};
    if (!parse_term(parser, &term)) goto fail;

    out_expression->lhs = arena_alloc(&parser->arena, sizeof(term));
    *out_expression->lhs = term;

    ParserSnapshot snapshot2 = {0};
    parser_make_snapshot(parser, &snapshot2);

    NodeExpressionTail tail = {0};
    if (parse_expression_tail(parser, &tail)) {
        out_expression->tail = arena_alloc(&parser->arena, sizeof(tail));
        *out_expression->tail = tail;
    } else parser_rewind(parser, &snapshot2);

    return true;

fail:
    parser_rewind(parser, &snapshot);
    return false;
}

bool parse_assignment(Parser *parser, NodeStatement *out_statement)
{
    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    if (!expect_token_type(&parser->tokens, TOKEN_IDENTIFIER,
        &out_statement->value.assignment.identifier)) goto fail;
    if (!expect_token_type(&parser->tokens, TOKEN_ASSIGNMENT, NULL)) goto fail;

    NodeExpression expression = {0};
    if (!parse_expression(parser, &expression)) goto fail;
    if (!expect_token_type(&parser->tokens, TOKEN_SEMICOLON, NULL)) goto fail;

    out_statement->type = STATEMENT_ASSIGNMENT;
    out_statement->value.assignment.expression = arena_alloc(&parser->arena, sizeof(expression));
    *out_statement->value.assignment.expression = expression;
    return true;

fail:
    parser_rewind(parser, &snapshot);
    return false;
}

bool parse_statement(Parser *parser, NodeStatement *out_statement)
{
    if (parser->tokens.count == 0) return false;

    ParserSnapshot snapshot = {0};
    parser_make_snapshot(parser, &snapshot);

    if (parse_assignment(parser, out_statement)) return true;
    parser_rewind(parser, &snapshot);

    NodeExpression expression = {0};
    if (!parse_expression(parser, &expression)) return false;
    if (!expect_token_type(&parser->tokens, TOKEN_SEMICOLON, NULL)) return false;

    out_statement->type = STATEMENT_EXPRESSION;
    out_statement->value.expression = arena_alloc(&parser->arena, sizeof(expression));
    *out_statement->value.expression = expression;

    return true;
}

bool parse_program(const Tokens *tokens, NodeProgram **out_program, Parser *parser)
{
    *out_program = arena_alloc(&parser->arena, sizeof(**out_program));
    memset(*out_program, 0, sizeof(**out_program));

    NodeProgram *program = *out_program;

    parser->tokens.arr = tokens->arr;
    parser->tokens.count = tokens->count;

    NodeStatement statement = {0};
    while (parse_statement(parser, &statement)) {
        program->statement = statement;

        NodeProgram *tail = arena_alloc(&parser->arena, sizeof(*tail));
        memset(tail, 0, sizeof(*tail));

        program->tail = tail;
        program = tail;
    }

    return parser->tokens.count == 0;
}

void print_indent(int indent)
{
    for (int i = 0; i < indent; i++) printf("  ");
}

#define print_with_indent(indent, ...) (print_indent(indent), printf(__VA_ARGS__))

void print_expression(const NodeExpression *expression, int indent);

void print_factor(const NodeFactor *factor, int indent)
{
    print_with_indent(indent, "(FACTOR\n");
    switch (factor->type) {
        case FACTOR_NUMBER:
            print_indent(indent + 1);
            print_token(factor->value.number);
            break;
        case FACTOR_IDENTIFIER:
            print_indent(indent + 1);
            print_token(factor->value.identifier);
            break;
        case FACTOR_EXPRESSION:
            print_expression(factor->value.expression, indent + 1);
            break;
        default:
            break;
    }
    print_with_indent(indent, ")\n");
}

void print_term_tail(const NodeTermTail *tail, int indent)
{
    switch (tail->type) {
        case TERM_TAIL_MUL: print_with_indent(indent, "[*]\n"); break;
        case TERM_TAIL_DIV: print_with_indent(indent, "[/]\n"); break;
        default: assert(false && "Unreachable");
    }
    print_factor(tail->rhs, indent);
    if (tail->tail != NULL) print_term_tail(tail->tail, indent);
}

void print_term(const NodeTerm *term, int indent)
{
    print_with_indent(indent, "(TERM\n");
    print_factor(term->lhs, indent + 1);
    if (term->tail != NULL) print_term_tail(term->tail, indent + 1);
    print_with_indent(indent, ")\n");
}

void print_expression_tail(const NodeExpressionTail *tail, int indent)
{
    switch (tail->type) {
        case EXPRESSION_TAIL_ADD: print_with_indent(indent, "[+]\n"); break;
        case EXPRESSION_TAIL_SUB: print_with_indent(indent, "[-]\n"); break;
        default: assert(false && "Unreachable");
    }
    print_term(tail->rhs, indent);
    if (tail->tail != NULL) print_expression_tail(tail->tail, indent);
}

void print_expression(const NodeExpression *expression, int indent)
{
    print_with_indent(indent, "(EXPRESSION\n");
    print_term(expression->lhs, indent + 1);
    if (expression->tail != NULL) print_expression_tail(expression->tail, indent + 1);
    print_with_indent(indent, ")\n");
}

void print_statement(const NodeStatement *statement)
{
    switch (statement->type) {
        case STATEMENT_NULL: break;
        case STATEMENT_ASSIGNMENT:
            print_with_indent(1, "(ASSIGNMENT\n");
            print_indent(2);
            print_token(statement->value.assignment.identifier);
            print_expression(statement->value.assignment.expression, 2);
            print_with_indent(1, ")\n");
            break;
        case STATEMENT_EXPRESSION:
            print_expression(statement->value.expression, 1);
            break;
        default: assert(false && "Unreachable");
    }
}

void print_program(const NodeProgram *program)
{
    printf("(PROGRAM\n\n");
    while (program->statement.type != STATEMENT_NULL) {
        print_statement(&program->statement);
        putchar('\n');
        program = program->tail;
    }
    printf(")\n");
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

    fclose(file);

    Tokens tokens = {0};
    tokenize(buffer, filename, &tokens);
    print_tokens(&tokens);

    Parser parser = {0};
    NodeProgram *program = NULL;
    if (parse_program(&tokens, &program, &parser)) printf("PARSER OK!\n\n");
    else printf("PARSER FAIL!\n\n");

    print_program(program);

    return 0;
}
