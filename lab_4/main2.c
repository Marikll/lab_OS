#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include "contract.h"
#include "input.h"

typedef struct {
    void *handle;
    cos_derivative_fn cos_derivative;
    convert_fn convert;
} library_t;

/* Загрузить библиотеку по пути и найти в ней функции контракта. 0 - успех. */
static int load_library(const char *path, library_t *lib){
    lib->handle = dlopen(path, RTLD_NOW);

    if (lib->handle == NULL){
        fprintf(stderr, "dlopen %s: %s\n", path, dlerror());
        return -1;
    }

    dlerror();      /* сбросить старую ошибку */
    *(void **)(&lib->cos_derivative) = dlsym(lib->handle, "cos_derivative");

    if (lib->cos_derivative == NULL){
        fprintf(stderr, "dlsym cos_derivative: %s\n", dlerror());
        dlclose(lib->handle);
        return -1;
    }

    *(void **)(&lib->convert) = dlsym(lib->handle, "convert");

    if (lib->convert == NULL){
        fprintf(stderr, "dlsym convert: %s\n", dlerror());
        dlclose(lib->handle);
        return -1;
    }

    return 0;
}

/* Программа №2: библиотеки загружаются во время работы по относительным путям. */
int main(int argc, char **argv){
    const char *paths[2] = { "./libimpl1.so", "./libimpl2.so" };

    if (argc == 3){
        paths[0] = argv[1];
        paths[1] = argv[2];
    }
    else if (argc != 1){
        fprintf(stderr, "Использование: %s [путь_к_библиотеке_1 путь_к_библиотеке_2]\n", argv[0]);
        return 2;
    }

    int current = 0;
    library_t lib;

    if (load_library(paths[current], &lib) == -1)
        return 1;

    printf("Используется реализация №%d (%s)\n", current + 1, paths[current]);
    printf("Команды: 0 - переключить реализацию | 1 a dx | 2 x | Ctrl+D - выход\n");

    char *line = NULL;
    size_t size = 0;

    while (getline(&line, &size, stdin) != -1){
        char *p = line;
        int command;

        if (parse_int(&p, &command) == -1){
            printf("Ошибка: неизвестная команда.\n");
            continue;
        }

        if (command == 0){
            if (!only_spaces(p)){
                printf("Ошибка: команда 0 не принимает аргументов.\n");
                continue;
            }

            int next = 1 - current;
            library_t new_lib;

            /* Сначала грузим новую: при ошибке продолжаем работать со старой. */
            if (load_library(paths[next], &new_lib) == -1){
                printf("Не удалось переключиться, остаётся реализация №%d.\n", current + 1);
                continue;
            }

            dlclose(lib.handle);
            lib = new_lib;
            current = next;
            printf("Теперь используется реализация №%d (%s)\n", current + 1, paths[current]);
        }
        else if (command == 1){
            command_derivative(p, lib.cos_derivative);
        }
        else if (command == 2){
            command_convert(p, lib.convert);
        }
        else {
            printf("Ошибка: неизвестная команда.\n");
        }
    }

    free(line);
    dlclose(lib.handle);
    return 0;
}
