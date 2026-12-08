#include <math.h>
#include <stdlib.h>
#include "contract.h"

/* Реализация №2: f'(a) = (f(a + dx) - f(a - dx)) / (2 * dx) */
float cos_derivative(float a, float dx){
    return (cosf(a + dx) - cosf(a - dx)) / (2.0f * dx);
}

static char *to_base(int x, unsigned int base){
    unsigned int value = (x < 0) ? 0u - (unsigned int)x : (unsigned int)x;
    char tmp[40];
    int count = 0;

    if (value == 0)
        tmp[count++] = '0';

    while (value > 0){
        tmp[count++] = (char)('0' + value % base);
        value /= base;
    }

    char *result = malloc((size_t)count + 2); 
    if (result == NULL)
        return NULL;

    int pos = 0;
    if (x < 0)
        result[pos++] = '-';

    while (count > 0)
        result[pos++] = tmp[--count];

    result[pos] = '\0';
    return result;
}

char *convert(int x){
    return to_base(x, 3);
}
