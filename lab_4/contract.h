#ifndef CONTRACT_H
#define CONTRACT_H

float cos_derivative(float a, float dx);
char *convert(int x);

typedef float (*cos_derivative_fn)(float, float);
typedef char *(*convert_fn)(int);

#endif
