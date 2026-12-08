#include <stdio.h>
#include <stdlib.h>
#include "contract.h"
#include "input.h"

/* Программа №1: библиотека определяется на этапе линковки. */
int main(void){
    char *line = NULL;
    size_t size = 0;

    printf("Команды: 1 a dx | 2 x | Ctrl+D - выход\n");

    while (getline(&line, &size, stdin) != -1){
        char *p = line;
        int command;

        if (parse_int(&p, &command) == -1){
            printf("Ошибка: неизвестная команда.\n");
            continue;
        }

        if (command == 1){
            command_derivative(p, cos_derivative);
        }
        else if (command == 2){
            command_convert(p, convert);
        }
        else if (command == 0){
            printf("Команда 0 не поддерживается: библиотека выбрана при линковке.\n");
        }
        else {
            printf("Ошибка: неизвестная команда.\n");
        }
    }

    free(line);
    return 0;
}
