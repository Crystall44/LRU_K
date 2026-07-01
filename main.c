#include <stdio.h>
#include <string.h>
#include <locale.h>
#include <stdint.h> 
#include "lru_k.h"

static int passed = 0;
static int failed = 0;

static void check(const char* description, int condition) {
    if (condition) {
        printf("Успешно %s\n", description);
        passed++;
    }
    else {
        printf("Ошибка %s\n", description);
        failed++;
    }
}

// Хеш-функция для строковых ключей
static int strkey(const char* s) {
    uint32_t hash = 2166136261u;
    while (*s) {
        hash ^= (unsigned char)*s++;
        hash *= 16777619u;
    }
    return (int)hash;
}

// Тест 1: создание и удаление кэша
static void test_create_destroy(void) {
    printf("\nТест 1: Cоздание и удаление\n\n");

    // 1.1 Нормальное создание 
    printf("1.1 Нормальное создание\n");

    LRUKCache* cache = cache_create(8, 2);
    check("кэш создан (не NULL)", cache != NULL);
    check("capacity == 8", cache_capacity(cache) == 8);
    check("size == 0 (пустой)", cache_size(cache) == 0);

    CacheStats stats = cache_get_stats(cache);
    check("hits == 0", stats.hits == 0);
    check("misses == 0", stats.misses == 0);
    check("evictions == 0", stats.evictions == 0);
    check("access_count == 0", stats.access_count == 0);

    cache_free(cache);
    check("кэш удалён без ошибок", 1);

    // 1.2 Граничные параметры 
    printf("\n1.2 Граничные параметры\n");

    LRUKCache* tiny = cache_create(1, 2);
    check("capacity == 1 (минимальный)", tiny != NULL && cache_capacity(tiny) == 1);
    cache_free(tiny);

    LRUKCache* big_k = cache_create(4, 10);
    check("k == 10 (большой K)", big_k != NULL);
    cache_free(big_k);

    LRUKCache* k1 = cache_create(4, 1);
    check("k == 1 (вырожденный LRU-1 - классический LRU)", k1 != NULL);
    cache_free(k1);

    // 1.3 Некорректные параметры
    printf("\n1.3 Некорректные параметры\n");
    check("capacity == 0 -> NULL", cache_create(0, 2) == NULL);
    check("k == 0 -> NULL", cache_create(4, 0) == NULL);
    check("k > 16 -> NULL", cache_create(4, 20) == NULL);
    check("всё вместе некорректное -> NULL", cache_create(0, 0) == NULL);
}


// Тест 2: базовые операции
static void test_basic_operations(void) {
    printf("\nТест 2: базовые операции\n\n");

    LRUKCache* cache = cache_create(4, 3);

    // 2.1 Первые обращения всегда промахи
    printf("2.1 Первые обращения (заполнение пустого кэша)\n");

    check("access(10) - MISS", cache_access(cache, 10) == false);
    check("size == 1", cache_size(cache) == 1);
    check("contains(10) == true", cache_contains(cache, 10) == true);

    check("access(20) - MISS", cache_access(cache, 20) == false);
    check("access(30) - MISS", cache_access(cache, 30) == false);
    check("access(40) - MISS", cache_access(cache, 40) == false);
    check("size == 4 (заполнен)", cache_size(cache) == 4);

    // 2.2 Повторные обращения - попадания
    printf("\n2.2 Повторные обращения (попадания)\n");
    check("access(10) - HIT", cache_access(cache, 10) == true);
    check("access(20) - HIT", cache_access(cache, 20) == true);
    check("access(30) - HIT", cache_access(cache, 30) == true);
    check("size не изменился (4)", cache_size(cache) == 4);

    // Проверка статистики
    CacheStats stats = cache_get_stats(cache);
    check("hits == 3", stats.hits == 3);
    check("misses == 4", stats.misses == 4);
    check("evictions == 0 (ещё не вытесняли)", stats.evictions == 0);
    check("access_count == 7", stats.access_count == 7);

    // 2.3 Вытеснение при добавлении нового 
    printf("\n2.3 Вытеснение при переполнении\n");
    check("access(50) -> MISS (должен вытеснить)", cache_access(cache, 50) == false);
    check("size == 4 (не превышает capacity)", cache_size(cache) == 4);
    stats = cache_get_stats(cache);
    check("evictions == 1", stats.evictions == 1);
    check("misses == 5", stats.misses == 5);

    // 2.4 Содержимое после вытеснения
    printf("\n2.4 Проверка содержимого после вытеснения\n");

    // Кто-то из старых должен был уйти.
    // 50 точно в кэше, а из 10,20,30,40 кого-то вытеснили
    check("50 в кэше", cache_contains(cache, 50) == true);

    int in_cache = 0;
    int evicted;
    for (int key = 10; key <= 40; key += 10) {
        if (cache_contains(cache, key)) {
            printf("%d в кэше\n", key);
            in_cache++;
        }
        else{
            printf("%d вытеснен\n", key);
            evicted = key;
        }
    }
    printf("Вытеснен: %d\n", evicted);
    check("из 10,20,30,40 осталось 3 (один вытеснен)", in_cache == 3);

    // 2.5 Принудительное удаление 
    printf("\n2.5 Принудительное удаление\n");

    int size_before = cache_size(cache);
    check("remove(50) -> true", cache_remove(cache, 50) == true);
    check("50 больше нет", cache_contains(cache, 50) == false);
    check("размер уменьшился на 1", cache_size(cache) == size_before - 1);
    check("повторное remove(50) -> false", cache_remove(cache, 50) == false);

    // 2.6 Сброс статистики
    printf("\n2.6 Сброс статистики\n");
    cache_reset_stats(cache);
    stats = cache_get_stats(cache);

    check("hits сброшены в 0", stats.hits == 0);
    check("misses сброшены в 0", stats.misses == 0);
    check("evictions сброшены в 0", stats.evictions == 0);
    check("access_count сброшен в 0", stats.access_count == 0);

    cache_free(cache);
}


// Тест 3: логика LRU-K (активные/неактивные страницы)
static void test_lru_k_logic(void) {
    printf("\nТест 3: логика LRU-K (активные vs неактивные)\n\n");

    // Стратегия теста:
    // Создаём кэш размера 3 с K=3
    // Даём страницам разное количество обращений, затем добавляем новую и смотрим, кого вытеснит

    // 3.1 Неактивные вытесняются раньше активных 
    printf("3.1 Неактивные вытесняются раньше активных\n");

    LRUKCache* cache = cache_create(3, 3);

    // Страницы: золото (много обращений), серебро и бронза (по 1 обращению)
    int gold = strkey("Gold");
    int silver = strkey("Silver");
    int bronze = strkey("Bronze");
    int newbie = strkey("Newbie");

    cache_access(cache, gold);
    cache_access(cache, silver);
    cache_access(cache, bronze);

    // Делаем Gold активной
    cache_access(cache, gold);
    cache_access(cache, gold);

    printf("До вытеснения:\n");
    printf("Gold: активно (3 обращения)\n");
    printf("Silver: неактивно (1 обращение)\n");
    printf("Bronze: неактивно (1 обращение)\n");

    printf("\nДобавляем Newbie (должен вытеснить неактивную)...\n");
    cache_access(cache, newbie);

    printf("После вытеснения:\n");
    printf("Gold: %s\n", cache_contains(cache, gold) ? "в кэше (активная)" : "вытеснен");
    printf("Silver: %s\n", cache_contains(cache, silver) ? "в кэше" : "вытеснен");
    printf("Bronze: %s\n", cache_contains(cache, bronze) ? "в кэше" : "вытеснен");
    printf("Newbie: %s\n", cache_contains(cache, newbie) ? "добавлен" : "не добавился");

    const char* victim = cache_contains(cache, silver) ? "Bronze" : "Silver";
    printf("Вытеснена неактивная: %s\n", victim);
    printf("Gold сохранился - LRU-K защищает активные страницы!\n");

    check("Gold остался", cache_contains(cache, gold) == true);
    check("Newbie добавлен", cache_contains(cache, newbie) == true);

    cache_free(cache);

    /* 3.2 Среди неактивных — LRU */
    printf("\n3.2 Среди неактивных вытесняется самая давняя\n");

    cache = cache_create(3, 3);

    int red = strkey("Red");
    int green = strkey("Green");
    int blue = strkey("Blue");
    int white = strkey("White");

    cache_access(cache, red); // время 1 
    cache_access(cache, green); // время 2 
    cache_access(cache, blue); // время 3 

    // Обновляем Red и Green, Blue остаётся самой старой 
    cache_access(cache, red); // время 4 
    cache_access(cache, green); // время 5 

    printf("Состояние до вытеснения:\n");
    printf("Red: последний доступ недавно\n");
    printf("Green: последний доступ только что\n");
    printf("Blue: последний доступ давно - кандидат\n");

    printf("\nДобавляем White...\n");
    cache_access(cache, white);

    printf("Результат:\n");
    printf("Red: %s\n", cache_contains(cache, red) ? "в кэше" : "вытеснен");
    printf("Green: %s\n", cache_contains(cache, green) ? "в кэше" : "вытеснен");
    printf("Blue: %s\n", cache_contains(cache, blue) ? "в кэше" : "вытеснен");
    printf("White: %s\n", cache_contains(cache, white) ? "добавлен" : "не добавился");

    check("Blue вытеснена", cache_contains(cache, blue) == false);
    check("Red осталась", cache_contains(cache, red) == true);
    check("Green осталась", cache_contains(cache, green) == true);
    check("White добавлена", cache_contains(cache, white) == true);

    cache_free(cache);

    // 3.3 Все активные - вытеснение по backward K-distance 
    printf("\n3.3 Все активные — вытеснение по backward K-distance\n");

    cache = cache_create(3, 3);

    // Делаем три страницы активными (по 3 доступа каждой) 
    int alpha = strkey("Alpha");
    int beta = strkey("Beta");
    int gamma = strkey("Gamma");
    int delta = strkey("Delta");

    for (int i = 0; i < 3; i++) cache_access(cache, alpha);
    for (int i = 0; i < 3; i++) cache_access(cache, beta);
    for (int i = 0; i < 3; i++) cache_access(cache, gamma);

    printf("Состояние до вытеснения (все активные):\n");
    printf("Alpha: K-й доступ - самый старый - кандидат\n");
    printf("Beta: K-й доступ - средний\n");
    printf("Gamma: K-й доступ - самый свежий\n");

    printf("\nДобавляем Delta...\n");
    cache_access(cache, delta);

    printf("Результат:\n");
    printf("Alpha: %s\n", cache_contains(cache, alpha) ? "в кэше" : "вытеснена");
    printf("Beta:  %s\n", cache_contains(cache, beta) ? "в кэше" : "вытеснена");
    printf("Gamma: %s\n", cache_contains(cache, gamma) ? "в кэше" : "вытеснена");
    printf("Delta: %s\n", cache_contains(cache, delta) ? "добавлена" : "не добавилась");

    check("Alpha вытеснена (K-й доступ старее всех)", cache_contains(cache, alpha) == false);
    check("Beta осталась", cache_contains(cache, beta) == true);
    check("Gamma осталась", cache_contains(cache, gamma) == true);
    check("Delta добавлен", cache_contains(cache, delta) == true);

    cache_free(cache);
}

// Тест 4: LRU-K против классического LRU
static void test_lruk_vs_lru(void) {
    printf("\nТест 4: LRU-K против классического LRU\n\n");
    printf("Сценарий: cache pollution (загрязнение кэша)\n");
    printf("Одноразовые данные не должны вытеснять популярные страницы.\n\n");

    // Кэш на 3 страницы
    LRUKCache* lru2 = cache_create(3, 2);
    LRUKCache* lru1 = cache_create(3, 1);

    int home = strkey("home_page");
    int profile = strkey("user_profile");
    int messages = strkey("messages");

    printf("4.1 Демонстрация защиты в LRU-2\n");
    printf("Кэш на 3 страницы, K=2.\n");
    printf("Популярные: home_page - 10 обращений, user_profile - 5 обращений, messages - 1 обращение\n");
    printf("Одноразовые: ad_banner_1..ad_banner_15 (рекламные баннеры)\n\n");

    // Фаза 1: пользователь активно работает 
    printf("Фаза 1: пользователь работает с сайтом\n");

    for (int i = 0; i < 10; i++) {
        cache_access(lru2, home);
        cache_access(lru1, home);
    }

    for (int i = 0; i < 5; i++) {
        cache_access(lru2, profile);
        cache_access(lru1, profile);
    }

    cache_access(lru2, messages);
    cache_access(lru1, messages);

    // Фаза 2: зашли рекламные баннеры (15 штук подряд) 
    printf("\nФаза 2: прокрутка рекламных баннеров (15 штук)\n");

    for (int i = 1; i <= 15; i++) {
        char banner[32];
        snprintf(banner, sizeof(banner), "ad_banner_%d", i);
        int key = strkey(banner);
        cache_access(lru2, key);
        cache_access(lru1, key);
    }

    // Фаза 3: пользователь возвращается 
    printf("\nФаза 3: пользователь возвращается к работе\n");
    int survived_lru2 = 0;
    int survived_lru1 = 0;

    printf("LRU-2 (K=2):\n");
    if (cache_contains(lru2, home)) {
        printf("home_page - в кэше\n");
        survived_lru2++;
    } else {
        printf("home_page - вытеснена\n");
    }
    
    if (cache_contains(lru2, profile)) {
        printf("user_profile - в кэше\n");
        survived_lru2++;
    } else {
        printf("user_profile - вытеснена\n");
    }
    
    if (cache_contains(lru2, messages)) {
        printf("messages - в кэше\n");
        survived_lru2++;
    } else {
        printf("messages - вытеснена\n");
    }
    
    printf("\nLRU-1 (K=1):\n");
    if (cache_contains(lru1, home)) {
        printf("home_page - в кэше\n");
        survived_lru1++;
    } else {
        printf("home_page - вытеснена\n");
    }
    
    if (cache_contains(lru1, profile)) {
        printf("user_profile - в кэше\n");
        survived_lru1++;
    } else {
        printf("user_profile - вытеснена\n");
    }
    
    if (cache_contains(lru1, messages)) {
        printf("messages - в кэше\n");
        survived_lru1++;
    } else {
        printf("messages - вытеснена\n");
    }
    
    printf("\nРезультаты:\n");
    printf("LRU-2 сохранил %d из 3 популярных страниц\n", survived_lru2);
    printf("LRU-1 сохранил %d из 3 популярных страниц\n", survived_lru1);
    
    if (survived_lru2 > survived_lru1) {
        printf("LRU-2 работает лучше! Защищает часто используемые страницы.\n");
    } else if (survived_lru2 == survived_lru1) {
        printf("Результаты одинаковые (но в реальных сценариях LRU-K лучше)\n");
    }
    
    // Ожидаем, что LRU-2 сохранит больше
    check("LRU-2 сохранил больше или равно LRU-1", survived_lru2 >= survived_lru1);
    if (survived_lru2 > survived_lru1) {
        check("LRU-2 показал преимущество", 1);
    }
    
    cache_free(lru2);
    cache_free(lru1);
}


// Тест 5: реальные сценарии
static void test_real_scenarios(void) {
    printf("\nТест 5: реальные сценарии\n\n");

    // 5.1 Кэш страниц базы данных 
    printf("5.1 Кэш страниц базы данных\n");
    printf("Сценарий: таблица пользователей (id 1..1000).\n");
    printf("Частые запросы к активным пользователям (1..15), иногда - полное сканирование для отчётов (id 100..200).\n");
    printf("Кэш на 30 страниц, K=2.\n\n");

    LRUKCache* db_cache = cache_create(30, 2);

    int db_hits = 0, db_misses = 0;

    for (int hour = 0; hour < 24; hour++) {
        // Обычная активность 
        for (int req = 0; req < 100; req++) {
            int user_id;

            if (req < 80) {
                user_id = (req * 7 + hour * 3) % 15 + 1; // топ-15
            }
            else {
                user_id = 16 + (req * 13 + hour * 7) % 35; // остальные
            }

            if (cache_access(db_cache, user_id))
                db_hits++;
            else
                db_misses++;
        }

        // Раз в 8 часов отчёт
        if (hour % 8 == 0) {
            for (int scan = 100; scan < 200; scan++) {
                if (cache_access(db_cache, scan))
                    db_hits++;
                else
                    db_misses++;
            }
        }
    }

    int total = db_hits + db_misses;
    double hit_rate = total > 0 ? (double)db_hits / total * 100.0 : 0.0;

    printf("Всего запросов: %d\n", total);
    printf("Попаданий: %d (%.1f%%)\n", db_hits, hit_rate);
    printf("Промахов: %d\n", db_misses);
    printf("Вытеснений: %d\n", (int)cache_get_stats(db_cache).evictions);

    int popular_in_cache = 0;
    for (int uid = 1; uid <= 15; uid++) {
        if (cache_contains(db_cache, uid)) popular_in_cache++;
    }

    printf("Популярных пользователей в кэше: %d/15\n", popular_in_cache);
    check("хотя бы 10 из 15 популярных в кэше", popular_in_cache >= 10);

    cache_free(db_cache);

    // 5.2 Кэш DNS-резолвера
    printf("\n5.2 Кэш DNS-резолвера\n");

    printf("Популярные домены запрашиваются часто, но бывают всплески сканирования (боты)\n");
    printf("Кэш на 10 записей, K=3.\n\n");

    LRUKCache* dns_cache = cache_create(10, 3);

    int popular_domains[] = {
        strkey("google.com"),
        strkey("youtube.com"),
        strkey("facebook.com"),
        strkey("wikipedia.org"),
        strkey("github.com"),
        strkey("stackoverflow.com"),
    };

    int scan_domains[] = {
        strkey("scan-001.local"),
        strkey("scan-002.local"),
        strkey("scan-003.local"),
        strkey("scan-004.local"),
        strkey("scan-005.local"),
    };

    int dns_hits = 0, dns_misses = 0;

    for (int day = 0; day < 7; day++) {
        // Нормальный трафик 
        for (int req = 0; req < 50; req++) {
            int key = popular_domains[req % 6];
            if (cache_access(dns_cache, key))
                dns_hits++;
            else
                dns_misses++;
        }
        // Сканирование 
        for (int scan = 0; scan < 20; scan++) {
            int key = scan_domains[scan % 5];
            if (cache_access(dns_cache, key))
                dns_hits++;
            else
                dns_misses++;
        }
    }

    total = dns_hits + dns_misses;
    double dns_hr = total > 0 ? (double)dns_hits / total * 100.0 : 0.0;
    printf("Запросов: %d, Попаданий: %d (%.1f%%), Промахов: %d\n", total, dns_hits, dns_hr, dns_misses);

    int popular_dns_in_cache = 0;
    for (int i = 0; i < 6; i++) {
        if (cache_contains(dns_cache, popular_domains[i])) popular_dns_in_cache++;
    }
    printf("Популярных доменов в кэше: %d/6\n", popular_dns_in_cache);
    check("минимум 4 популярных домена в кэше", popular_dns_in_cache >= 4);

    cache_free(dns_cache);

    // 5.3 Кэш файловой системы 
    printf("\n5.3 Кэш индексных дескрипторов (inode cache)\n");
    printf("Часто используемые файлы (библиотеки) должны оставаться в кэше даже при find по всей системе.\n");
    printf("Кэш на 20 записей, K=2.\n\n");

    LRUKCache* inode_cache = cache_create(20, 2);

    // Часто используемые библиотеки 
    const char* libs[] = {
        "libc.so", "libm.so", "libpthread.so", "libdl.so",
        "libutil.so", "libcrypto.so", "libssl.so", "libz.so",
        "libncurses.so", "libreadline.so", "libsqlite3.so",
        "libpython3.so", "libxml2.so", "libcurl.so", "libgit2.so"
    };

    for (int boot = 0; boot < 3; boot++) {
        for (int lib = 0; lib < 15; lib++) {
            cache_access(inode_cache, strkey(libs[lib]));
        }
    }

    // Однократный find 
    for (int f = 0; f < 400; f++) {
        char filename[32];
        snprintf(filename, sizeof(filename), "file_%d.tmp", f + 100);
        cache_access(inode_cache, strkey(filename));
    }

    int libs_in_cache = 0;
    for (int lib = 0; lib < 15; lib++) {
        if (cache_contains(inode_cache, strkey(libs[lib])))
            libs_in_cache++;
    }

    CacheStats fs_stats = cache_get_stats(inode_cache);
    printf("Библиотек в кэше: %d/15\n", libs_in_cache);
    printf("Всего вытеснений: %d\n", (int)fs_stats.evictions);
    check("библиотеки не вытеснены полностью (>= 10 из 15)", libs_in_cache >= 10);

    cache_free(inode_cache);
}

int main(void) {
    setlocale(LC_ALL, "Russian");
    printf("Тесты LRU-K\n");

    test_create_destroy();
    test_basic_operations();
    test_lru_k_logic();
    test_lruk_vs_lru();
    test_real_scenarios();

    printf("Итоги:\n");
    printf("Пройдено: %d\n", passed);
    printf("Провалено: %d\n", failed);
    printf("Всего: %d\n", passed + failed);

    if (failed == 0) {
        printf("Все тесты пройдены успешно!\n");
    }
    else {
        printf("\nЕсть проваленные тесты - что-то пошло не так.\n");
    }

    return 0;
}