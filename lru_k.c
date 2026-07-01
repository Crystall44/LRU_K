#include "lru_k.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// Внутренние структуры данных

// Узел двусвязного списка
// Используется для организации очередей активных и неактивных страниц
// Встроен прямо в CacheEntry, а не через указатель
typedef struct ListNode {
	struct ListNode* prev;
	struct ListNode* next;
}ListNode;

// Запись кэша - представляет одну страницу
typedef struct {
	int key; // ключ страницы

	// История временных меток последних обращений
	// Храним до K последних меток в кольцевом буфере
	// history[0] самая старая из сохранённых, history[history_len-1] самая свежая
	uint64_t history[16]; // максимальное K = 16

	int history_count; // сколько меток реально записано
	int history_start; // индекс самой старой метки в кольцевом буфере

	ListNode list_node; // Встроенный узел для очереди
	bool is_active; // true если history_count >= k

	// Для хэш-таблицы - следующие элементы при коллизиях (метод цепочек)
	struct CacheEntry* hash_next;
} CacheEntry;

// Основная структура кэша
struct LRUKCache {
	// Параметры
	int capacity; // максимальный размер кэша
	int k; // Параметр K

	// Время
	uint64_t current_time; // монотонный счетчик обращений

	// Очереди
	ListNode active_head; // голова очереди активных страниц (history_len >= k)
	ListNode inactive_head; // голова очереди неактивных страниц (history_len < k)

	int active_count; // количество элементов в активной очереди
	int inactive_count; // количество в неактивной

	// Хеш-таблица для быстрого поиска по ключу
	CacheEntry** hash_table;
	int hash_size;

	// Статистика
	CacheStats stats;

	// Пул записей
	CacheEntry* entries;
	int entries_count; // сколько всего аллоцировано
	CacheEntry* free_list; // список свободных записей
};

// Константы и вспомогательные функции
#define MAX_K 16
#define HASH_SIZE 256  // фиксированный размер хеш-таблицы 

// Простая хеш-функция
static inline int hash_key(int key) {
	return ((int)(unsigned int)key * 2654435761u) & (HASH_SIZE - 1);
}

// Инициализация узла списка
static inline void list_node_init(ListNode* node) {
	node->prev = node;
	node->next = node;
}

// Вставка узла в конец списка
static inline void list_push_back(ListNode* head, ListNode* node) {
	node->prev = head->prev; // node.prev = бывший последний
	node->next = head; // node.next = голова

	head->prev->next = node; // бывший последний.next = node
	head->prev = node; // голова.prev = node (теперь node последний)
}

// Удаление узла из списка
static inline void list_remove(ListNode* node) {
	node->prev->next = node->next;
	node->next->prev = node->prev;

	node->prev = node;
	node->next = node;
}

// Проверка, пуст ли список
static inline bool list_empty(const ListNode* head) {
	return head->next == head;
}

// Получение первого элемента списка
static inline ListNode* list_front(const ListNode* head) {
	return list_empty(head) ? NULL : head->next;
}

// Дано: указатель на поле list_node внутри CacheEntry
// Найти: указатель на начало самой CacheEntry
// Смещение list_node внутри структуры известно компилятору (offsetof)
// Вычитаем смещение из адреса - получаем начало структуры
static inline CacheEntry* entry_from_node(ListNode* node) {
	return (CacheEntry*)((char*)node - offsetof(CacheEntry, list_node));
}


// Работа с историей обращений

// Добавление временной метки в историю страницы
static void history_add(CacheEntry* entry, uint64_t time, int k) {
	if (entry->history_count < k) {
		// Буфер ещё не заполнен - просто добавляем
		// Новая метка пишется в первую свободную ячейку за существующими
		entry->history[(entry->history_start + entry->history_count) % MAX_K] = time;
		entry->history_count++;
	}
	else {
		// Буфер уже содержит ровно K меток - окно полное
		// Перезаписываем самую старую метку (она по индексу start) новой и сдвигаем start на следующую, которая теперь становится самой старой
		// history_count не меняется - остаётся равно K
		entry->history[entry->history_start] = time;
		entry->history_start = (entry->history_start + 1) % MAX_K;

		// Пример: K=3, start=0, метки [t1, t2, t3], приходит t4
		// t4 пишется в history[0] на место t1, start становится 1
		// Теперь окно: [t4, t2, t3]
	}
}

// Получение K-й с конца метки времени
// Для активной страницы это самая старая метка в окне
// Для неактивной - возвращает 0
static uint64_t history_get_kth(const CacheEntry* entry, int k) {
	if (entry->history_count < k) {
		return 0; // недостаточно обращений
	}

	// Самая старая местка находится на старте
	return entry->history[entry->history_start];
}

// Получение последней метки времени (самой свежей)
static uint64_t history_get_last(const CacheEntry* entry) {
	if (entry->history_count == 0) {
		return 0;
	}

	int last_i = (entry->history_start + entry->history_count - 1) % MAX_K;
	return entry->history[last_i];
}

// Управление памятью записей

// Выделение записи из пула предварительно аллоцированных CacheEntry
// Все записи созданы один раз при cache_create() в массиве cache->entries и связаны в односвязный список через поле hash_next
static CacheEntry* entry_alloc(LRUKCache* cache) {
	if (cache->free_list) {
		CacheEntry* entry = cache->free_list; // голова списка свободных
		cache->free_list = entry->hash_next; // сдвигаем голову на следующую

		memset(entry, 0, sizeof(CacheEntry)); // чистим всё (ключ, историю и флаги)
		list_node_init(&entry->list_node); // узел очерези изолирован

		return entry;
	}
	return NULL; // пул исчерпан
}

// Возврат записи обратно в пул свободных
// Кладём запись в голову free_list
// Поле hash_next переиспользуется как указатель на следующую свободную запись
static void entry_free(LRUKCache* cache, CacheEntry* entry) {
	entry->hash_next = cache->free_list; // текущая голова становится следующей

	cache->free_list = entry; // возвращаемая запись - новая голова
}

// Хеш-таблица (метод цепочек)
// Используется для быстрого поиска CacheEntry по ключу

// Возвращает указатель на ячейку (слот) хеш-таблицы для данного ключа
static CacheEntry** hash_find_slot(LRUKCache* cache, int key) {
	return &cache->hash_table[hash_key(key)];
}

// Поиск записи по ключу
// Проходит по цепочке коллизий, начиная с нужного слота
static CacheEntry* hash_lookup(LRUKCache* cache, int key) {
	int slot = hash_key(key);
	CacheEntry* entry = cache->hash_table[slot]; // голова цепочки

	while (entry) {
		if (entry->key == key) return entry;
		entry = entry->hash_next; // идем по цепочке
	}
	return NULL; // нет такой записи
}

// Вставка записи в хеш-таблицу
static void hash_insert(LRUKCache* cache, CacheEntry* entry) {
	int slot = hash_key(entry->key);
	entry->hash_next = cache->hash_table[slot]; // цепляем старую голову
	cache->hash_table[slot] = entry; // новая запись это голова
}

// Удаление записи из хеш-таблицы по ключу
static bool hash_remove(LRUKCache* cache, int key) {
	int slot = hash_key(key);

	// Используем указатель на указатель чтобы менять связь "родительского" указателя напрямую
	CacheEntry** slot_ptr = &cache->hash_table[slot];

	while (*slot_ptr) {
		CacheEntry* entry = *slot_ptr;
		if (entry->key == key) {
			*slot_ptr = entry->hash_next; // Перекидываем ссылку
			return true;
		}
		slot_ptr = &entry->hash_next; // двигаемся дальше по цепочке
	}
	return false;
}

// Логика выбора жертвы при вытеснении

// Выбираем страницу для вытеснения. Приоритеты:
// 1. Неактивные страницы - среди них выбираем с самым старым последним доступом
// 2. Если неактивных нет - активные с наибольшим backward K-distance
// то есть те, чей K-й доступ был раньше всех
static CacheEntry* select_victim(LRUKCache* cache) {
	// Сначала пробуем найти жертву среди неактивных
	// Неактивные это те, к кому обратились менее K раз
	if (!list_empty(&cache->inactive_head)) {
		CacheEntry* victim = NULL;
		uint64_t oldest_time = UINT64_MAX;

		for (ListNode* node = cache->inactive_head.next;
			node != &cache->inactive_head;
			node = node->next) {
			CacheEntry* entry = entry_from_node(node);
			uint64_t last = history_get_last(entry); // время последнего доступа

			if (last < oldest_time) {
				// Чем меньше время - тем старее
				oldest_time = last;
				victim = entry;
			}
		}

		return victim; // нашли неактивную жертву
	}

	// Неактивных нет, вытесняем среди активных
	// У всех активных есть по K меток в истории. Сравниваем расстояние от "сейчас" до K-го с конца доступа
	if (!list_empty(&cache->active_head)) {
		CacheEntry* victim = NULL;
		uint64_t worst_time = UINT64_MAX; // ищем наименьшую (самую старую) метку

		for (ListNode* node = cache->active_head.next;
			node != &cache->active_head;
			node = node->next) {
			CacheEntry* entry = entry_from_node(node);

			uint64_t time;
			if (cache->k == 1) {
				// Классический LRU: сравниваем по последнему доступу
				time = history_get_last(entry);
			}
			else {
				// LRU-K: сравниваем по K-му доступу (backward K-distance)
				time = history_get_kth(entry, cache->k);
			}

			if (time < worst_time) {
				worst_time = time;
				victim = entry;
			}
		}

		return victim;
	}

	return NULL; // Кэш пуст, нечего вытеснять
}

// Перемещение записи в нужную очередь при изменении статуса активности
// Вызывается после добавления новой метки в историю
static void update_queue(LRUKCache* cache, CacheEntry* entry) {
	// Уменьшаем счётчик старой очереди
	if (entry->is_active) {
		cache->active_count--;
	}
	else {
		cache->inactive_count--;
	}

	list_remove(&entry->list_node); // вырезаем из текущей очереди 

	// Определяем новый статус
	bool is_active = (entry->history_count >= cache->k);

	if (is_active) {
		list_push_back(&cache->active_head, &entry->list_node);
		cache->active_count++;
	}
	else {
		list_push_back(&cache->inactive_head, &entry->list_node);
		cache->inactive_count++;
	}

	entry->is_active = is_active;
}

// Публичный API - создание и уничтожение кэша
LRUKCache* cache_create(int capacity, int k) {
	// Нулевой кэш или K=0 не имеют смысла
	if (capacity == 0 || k <= 0 || k > MAX_K) {
		return NULL;
	}

	// calloc обнуляет всю структуру
	LRUKCache* cache = calloc(1, sizeof(LRUKCache));
	if (!cache) return NULL;

	cache->capacity = capacity;
	cache->k = k;
	cache->current_time = 0; // монотонный счетчик. каждое обращение +1

	// Инициализируем sentinel-головы очередей
	list_node_init(&cache->active_head);
	list_node_init(&cache->inactive_head);

	// Хеш-таблица фиксированного размера
	cache->hash_size = HASH_SIZE;
	cache->hash_table = calloc(HASH_SIZE, sizeof(CacheEntry*));

	if (!cache->hash_table) {
		free(cache);
		return NULL;
	}

	// Пул записей: один malloc на все CacheEntry, которые когда-либо понадобятся
	cache->entries = calloc(capacity, sizeof(CacheEntry));
	if (!cache->entries) {
		free(cache->hash_table);
		free(cache);
		return NULL;
	}

	// Строим free list: каждая запись указывает на предыдущую голову,становясь новой головой
	for (int i = 0; i < capacity; i++) {
		list_node_init(&cache->entries[i].list_node);

		cache->entries[i].hash_next = cache->free_list; // Цепляем старую голову
		cache->free_list = &cache->entries[i]; // Новая голова - мы
	}
	cache->entries_count = capacity;

	return cache;
}

// Основная операция - доступ к странице
bool cache_access(LRUKCache* cache, int key) {
	if (!cache) return false;

	// Виртуальное время: каждый вызов cache_access продвигает счётчик
	// Это позволяет сравнивать давность обращений без привязки к системному времени, и без риска переполнения на практике
	cache->current_time++;
	cache->stats.access_count++;

	CacheEntry* entry = hash_lookup(cache, key);

	if (entry) {
		// страница уже в кэше
		cache->stats.hits++;

		// Обновляем историю
		history_add(entry, cache->current_time, cache->k);

		// Перемещаем в правильную очередь (учитывая новый статус активности)
		update_queue(cache, entry);

		return true;
	}

	// страницы нет в кэше, нужно добавить
	cache->stats.misses++;

	// Вытеснение: если кэш полон, удаляем жертву
	int current_size = cache->active_count + cache->inactive_count;
	if (current_size >= cache->capacity) {
		CacheEntry* victim = select_victim(cache);

		if (!victim) {
			return false; // кэш пуст и capacity=0? Не должно случиться, но защита
		}

		// Полное удаление жертвы из всех структур
		hash_remove(cache, victim->key); // из хэш-таблицы
		list_remove(&victim->list_node); // из очереди
		if (victim->is_active) {
			// обнуляем счетчики
			cache->active_count--;
		}
		else cache->inactive_count--;

		cache->stats.evictions++;
		entry_free(cache, victim); 
	}

	// Аллоцируем свежую запись и заполняем
	CacheEntry* new_entry = entry_alloc(cache);
	if (!new_entry) {
		return false; // пул исчерпан
	}

	new_entry->key = key;
	history_add(new_entry, cache->current_time, cache->k); // первая метка

	// Новая запись
	if (new_entry->history_count >= cache->k) {
		list_push_back(&cache->active_head, &new_entry->list_node);
		cache->active_count++;
		new_entry->is_active = true;
	}
	else {
		list_push_back(&cache->inactive_head, &new_entry->list_node);
		cache->inactive_count++;
		new_entry->is_active = false;
	}

	hash_insert(cache, new_entry);

	return false; // был промах
}

// Вспомогательные операции

// Удаление конкретной страницы
bool cache_remove(LRUKCache* cache, int key) {
	if (!cache) return false;

	CacheEntry* entry = hash_lookup(cache, key);
	if (!entry) return false;

	list_remove(&entry->list_node);
	if (entry->is_active) {
		cache->active_count--;
	}
	else cache->inactive_count--;

	hash_remove(cache, key);
	entry_free(cache, entry);

	return true;
}

// Проверка наличия ключа
bool cache_contains(const LRUKCache* cache, int key) {
	if (!cache) return false;
	return hash_lookup((LRUKCache*)cache, key) != NULL;
}

// Текущий размер
int cache_size(const LRUKCache* cache) {
	if (!cache) return 0;
	return cache->active_count + cache->inactive_count;
}

// Простая выдача сохранённого capacity
int cache_capacity(const LRUKCache* cache) {
	if (!cache) return 0;
	return cache->capacity;
}

// Статистика
CacheStats cache_get_stats(const LRUKCache* cache) {
	if (!cache) return (CacheStats) { 0 };
	return cache->stats;
}

// Сброс статистики
void cache_reset_stats(LRUKCache* cache) {
	if (cache) memset(&cache->stats, 0, sizeof(CacheStats));
}

// Полное уничтожение кэша
void cache_free(LRUKCache* cache) {
	if (!cache) return;
	free(cache->hash_table);
	free(cache->entries);
	free(cache);
}