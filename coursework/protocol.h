#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>
#include <string.h>

/*
 * Текстовый протокол поверх TCP: одна команда или одно сообщение = одна строка, оканчивающаяся '\n'.
 *
 * Клиент -> сервер:
 *   LOGIN <логин>               войти на сервер
 *   MSG <логин> <текст>         личное сообщение
 *   GCREATE <группа>            создать группу (создатель входит в неё автоматически)
 *   GJOIN <группа>              вступить в группу
 *   GLEAVE <группа>             выйти из группы
 *   GMSG <группа> <текст>       сообщение в группу
 *   USERS | GROUPS              списки пользователей онлайн / групп
 *   MEMBERS <группа>            участники группы
 *   QUIT                        выйти
 *
 * Сервер -> клиент:
 *   OK <текст>                  команда выполнена
 *   ERR <текст>                 ошибка
 *   MSG <от> <текст>            входящее личное сообщение
 *   GMSG <группа> <от> <текст>  входящее сообщение группы
 *   INFO <текст>                служебное уведомление
 *   USERS <л1> <л2> ...         ответ на USERS
 *   GROUPS <г1> <г2> ...        ответ на GROUPS
 *   MEMBERS <группа> <л1> ...   ответ на MEMBERS
 */

#define DEFAULT_PORT  5555
#define MAX_LOGIN     32        /* длина логина и названия группы */
#define MAX_GROUP     32
#define MAX_TEXT      1024      /* длина текста сообщения, байт */
#define MAX_LINE      2048      /* максимальная строка клиент -> сервер, включая '\n' */
#define MAX_SRV_LINE  16384     /* максимальная строка сервер -> клиент, включая '\n' */

static inline int valid_name(const char *s, size_t max) {
    size_t n = strlen(s);

    if (n == 0 || n > max)
        return 0;

    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok)
            return 0;
    }
    return 1;
}

#endif
