#ifndef INPUT_H
#define INPUT_H

#include <errno.h>
#include <float.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "contract.h"

static inline int parse_float(char **p, float *out){
    char *end;
    errno = 0;
    float v = strtof(*p, &end);

    if (end == *p || errno == ERANGE)
        return -1;
    if (v != v || v > FLT_MAX || v < -FLT_MAX)    
        return -1;

    *out = v;
    *p = end;
    return 0;
}

static inline int parse_int(char **p, int *out){
    char *end;
    errno = 0;
    long v = strtol(*p, &end, 10);

    if (end == *p || errno == ERANGE || v < INT_MIN || v > INT_MAX)
        return -1;

    *out = (int)v;
    *p = end;
    return 0;
}

static inline int only_spaces(const char *p){
    while (*p != '\0'){
        if (!isspace((unsigned char)*p))
            return 0;
        p++;
    }
    return 1;
}

static inline void command_derivative(char *args, cos_derivative_fn f){
    float a, dx;

    if (parse_float(&args, &a) == -1 || parse_float(&args, &dx) == -1 || !only_spaces(args)){
        printf("Ошибка: команда 1 принимает два числа: a и dx.\n");
        return;
    }

    if (dx == 0.0f){
        printf("Ошибка: dx не может быть равно нулю.\n");
        return;
    }

    printf("cos'(%g) при dx = %g: %.7f\n", a, dx, f(a, dx));
}

static inline void command_convert(char *args, convert_fn f){
    int x;

    if (parse_int(&args, &x) == -1 || !only_spaces(args)){
        printf("Ошибка: команда 2 принимает одно целое число x.\n");
        return;
    }

    char *result = f(x);

    if (result == NULL){
        printf("Ошибка: не удалось выделить память.\n");
        return;
    }

    printf("%d -> %s\n", x, result);
    free(result);
}

#endif
