%{
#include <stdio.h>

static int result;
int yylex(void);
void yyerror(const char *message);
%}

%token NUMBER 300
%left '+' '-'
%left '*'
%right NEG

%%
input : expr '\n'           { result = $1; }
      ;
expr  : NUMBER
      | expr '+' expr       { $$ = $1 + $3; }
      | expr '-' expr       { $$ = $1 - $3; }
      | expr '*' expr       { $$ = $1 * $3; }
      | '(' expr ')'        { $$ = $2; }
      | '-' expr %prec NEG  { $$ = -$2; }
      ;
%%

int yylex(void)
{
    int c;
    do {
        c = getchar();
    } while (c == ' ' || c == '\t');

    if (c >= '0' && c <= '9') {
        ungetc(c, stdin);
        if (scanf("%9d", &yylval) == 1)
            return NUMBER;
    }
    return c == EOF ? 0 : c;
}

void yyerror(const char *message)
{
    fprintf(stderr, "calculatrice: %s\n", message);
}

/* Résultat du calcul. */
int main(void)
{
    int status = yyparse();
    if (status == 0)
        printf("result: %d\n", result);
    return status;
}
