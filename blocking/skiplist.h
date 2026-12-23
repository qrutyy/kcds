/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Originail author: Daniel Vlasenco @spisladqo
 *
 * Modified by Mikhail Gavrilenko on (11.03.25 - last_change)
 * Changes:
 * - add kcds_skiplist_prev, kcds_skiplist_last
 * - edit input types
 */

#ifndef SKIPLIST_H
#define SKIPLIST_H

#include <linux/module.h>

#define KCDS_SKIPLIST_HEAD_KEY ((u64)0)
#define KCDS_SKIPLIST_HEAD_VALUE NULL
#define KCDS_SKIPLIST_TAIL_KEY ((u64)U64_MAX)
#define KCDS_SKIPLIST_TAIL_VALUE ((u64)0)
#define KCDS_SKIPLIST_MAX_LVL 20

struct kcds_skiplist_node {
	struct kcds_skiplist_node *next;
	struct kcds_skiplist_node *lower;
	u64 key;
	void *value;
};

struct kcds_skiplist {
	struct kcds_skiplist_node *head;
	s32 head_lvl;
	s32 max_lvl;
};

/**
 * Simply initialises the skiplist.
 * Allocates it using cache (node_cache).
 * Adds two-side guards in skiplist.
 *
 * @param node_cache - node_cache
 *
 * @return skiplist general structure
 */
struct kcds_skiplist *kcds_skiplist_init(struct kmem_cache *node_cache);

/**
 * Searches for node with similar key in provided skiplist.
 *
 * @param sl - skiplist to search in
 * @param key - key
 *
 * @return node on success, NULL on fail (mem alloc fail)
 */
struct kcds_skiplist_node *kcds_skiplist_find_node(struct kcds_skiplist *sl, u64 key);

/**
 * Frees the allocated resources of skiplist.
 * Deallocates the cache mem by iterating through the general skiplist structure
 *
 * @param sl - skiplist structure
 * @param node_cache
 * @param value_cache
 *
 * @return void
 */
void kcds_skiplist_free(struct kcds_skiplist *sl, struct kmem_cache *node_cache, struct kmem_cache *value_cache);

// prints the skiplist structure
void kcds_skiplist_print(struct kcds_skiplist *sl);

/**
 * Inserts node with key-value data into the skiplist.
 *
 * @param sl - skiplist structure
 * @param key - key
 * @param value - pointer to struct (value) stored under the key
 * @param node_cache
 * @param value_cache (not used)
 *
 * @return inserted node on success, NULL on fail
 */
struct kcds_skiplist_node *kcds_skiplist_insert(struct kcds_skiplist *sl, u64 key, void *data, struct kmem_cache *node_cache, struct kmem_cache *value_cache);

/**
 * Removes the node from the structure. Frees the allocated mem.
 *
 * @param sl - skiplist
 * @param key - key
 * @param value_cache
 *
 * @return void
 */
void kcds_skiplist_remove(struct kcds_skiplist *sl, u64 key, struct kmem_cache *value_cache);

/**
 * Searches for node with maximum key being smaller than provided one.
 *
 * @param sl - skiplist
 * @param key - key
 * @param prev_key - pointer to prev_key
 *
 * @return node on success (with provided key), NULL on fail
 * !Note: also writes in prev_key the found node's key
 */
struct kcds_skiplist_node *kcds_skiplist_prev(struct kcds_skiplist *sl, u64 key, u64 *prev_key);

/**
 * Simply returns the last_key from skiplist.
 * It is stored in the general structure.
 */
u64 kcds_skiplist_last(struct kcds_skiplist *sl);

// Checks if the next node from head is NULL
bool kcds_skiplist_is_empty(struct kcds_skiplist *sl);

#endif
