#include "bridge_internal.h"

#include <stdlib.h>
#include <string.h>

#define WM_ID_TABLE_INITIAL_CAPACITY 16u

void wm_id_table_init(WmIdTable *table) {
	if (table == NULL) {
		return;
	}
	table->values = NULL;
	table->generations = NULL;
	table->used = NULL;
	table->capacity = 0;
	table->count = 0;
}

void wm_id_table_destroy(WmIdTable *table) {
	if (table == NULL) {
		return;
	}
	free(table->values);
	free(table->generations);
	free(table->used);
	wm_id_table_init(table);
}

static bool wm_id_table_grow(WmIdTable *table) {
	uint32_t new_capacity = table->capacity == 0
		? WM_ID_TABLE_INITIAL_CAPACITY
		: table->capacity;
	while (new_capacity == table->capacity) {
		if (new_capacity > UINT32_MAX / 2u) {
			return false;
		}
		new_capacity *= 2u;
	}
	if ((size_t)new_capacity > SIZE_MAX / sizeof(void *) ||
			(size_t)new_capacity > SIZE_MAX / sizeof(uint32_t) ||
			(size_t)new_capacity > SIZE_MAX / sizeof(bool)) {
		return false;
	}
	void **new_values = calloc(new_capacity, sizeof(void *));
	uint32_t *new_generations = calloc(new_capacity, sizeof(uint32_t));
	bool *new_used = calloc(new_capacity, sizeof(bool));
	if (new_values == NULL || new_generations == NULL || new_used == NULL) {
		free(new_values);
		free(new_generations);
		free(new_used);
		return false;
	}
	if (table->capacity > 0) {
		memcpy(new_values, table->values, table->capacity * sizeof(void *));
		memcpy(new_generations, table->generations,
			table->capacity * sizeof(uint32_t));
		memcpy(new_used, table->used, table->capacity * sizeof(bool));
	}
	free(table->values);
	free(table->generations);
	free(table->used);
	table->values = new_values;
	table->generations = new_generations;
	table->used = new_used;
	table->capacity = new_capacity;
	return true;
}

bool wm_id_table_alloc(WmIdTable *table, void *value, uint64_t *out_id) {
	if (table == NULL || out_id == NULL) {
		return false;
	}
	uint32_t index = table->capacity;
	for (uint32_t i = 0; i < table->capacity; i++) {
		if (!table->used[i]) {
			index = i;
			break;
		}
	}
	if (index == table->capacity) {
		uint32_t old_capacity = table->capacity;
		if (!wm_id_table_grow(table)) {
			return false;
		}
		index = old_capacity;
	}
	if (table->generations[index] == 0) {
		table->generations[index] = 1;
	}
	table->values[index] = value;
	table->used[index] = true;
	table->count++;
	uint64_t generation = table->generations[index];
	*out_id = (generation << 32) | (uint64_t)(index + 1u);
	return true;
}

bool wm_id_table_free(WmIdTable *table, uint64_t id) {
	if (table == NULL) {
		return false;
	}
	uint32_t slot = (uint32_t)(id & 0xffffffffu);
	uint32_t generation = (uint32_t)(id >> 32);
	if (slot == 0 || slot > table->capacity || generation == 0) {
		return false;
	}
	uint32_t index = slot - 1u;
	if (!table->used[index] || table->generations[index] != generation) {
		return false;
	}
	uint32_t next = table->generations[index] + 1u;
	if (next == 0) {
		next = 1;
	}
	table->generations[index] = next;
	table->values[index] = NULL;
	table->used[index] = false;
	table->count--;
	return true;
}

bool wm_id_table_validate(const WmIdTable *table, uint64_t id,
		void **out_value) {
	if (table == NULL) {
		return false;
	}
	uint32_t slot = (uint32_t)(id & 0xffffffffu);
	uint32_t generation = (uint32_t)(id >> 32);
	if (slot == 0 || slot > table->capacity || generation == 0) {
		return false;
	}
	uint32_t index = slot - 1u;
	if (!table->used[index] || table->generations[index] != generation) {
		return false;
	}
	if (out_value != NULL) {
		*out_value = table->values[index];
	}
	return true;
}
