#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct WmIdTable {
	void **values;
	uint32_t *generations;
	bool *used;
	uint32_t capacity;
	uint32_t count;
} WmIdTable;

void wm_id_table_init(WmIdTable *table);
void wm_id_table_destroy(WmIdTable *table);
bool wm_id_table_alloc(WmIdTable *table, void *value, uint64_t *out_id);
bool wm_id_table_free(WmIdTable *table, uint64_t id);
bool wm_id_table_validate(const WmIdTable *table, uint64_t id, void **out_value);
