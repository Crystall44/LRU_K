#ifndef LRU_K_H
#define LRU_K_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

// LRU-K алгоритм вытеснения кэша
// K - количество отслеживаемых обращений для определения "активности" страницы
// Страница с K+ обращениями защищена от вытеснения сильнее, чем "незрелые" страницы
// Типичные значения K: 2 (баланс), 3-5 (строже к пикам нагрузки)
typedef struct LRUKCache LRUKCache;

// Статистика работы кэша
typedef struct {
	uint64_t hits; // успешные обращения (64 бита исключает переполнение)
	uint64_t misses; // промахи
	uint64_t evictions; // количество вытеснений
	uint64_t access_count; // общее число обращений
} CacheStats;

// Создание кэша:
// capacity - максимальное количество страниц в кэше
// k - параметр K алгоритма
LRUKCache* cache_create(int capacity, int k);

// Обращение к странице с ключом key
// Если страница есть в кэше - обновляет историю, возвращает true
// Если нет - добавляет в кэш (возможно с вытеснением), возвращает false
bool cache_access(LRUKCache* cache, int key);

// Принудительное удаление страницы из кэша
bool cache_remove(LRUKCache* cache, int key);

// Проверка наличия страницы в кэше
bool cache_contains(const LRUKCache* cache, int key);

// Текущий размер кэша
int cache_size(const LRUKCache* cache);

// Максимальный размер
int cache_capacity(const LRUKCache* cache);

// Получение статистики
CacheStats cache_get_stats(const LRUKCache* cache);

// Сброс статистики
void cache_reset_stats(LRUKCache* cache);

// Полное уничтожение кэша и освобождение памяти
void cache_free(LRUKCache* cache);

#endif