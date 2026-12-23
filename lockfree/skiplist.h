/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef SKIPLIST_H
#define SKIPLIST_H

#include <linux/module.h>

#define KCDS_SKIPLIST_HEAD_KEY ((u64)0)
#define KCDS_SKIPLIST_HEAD_VALUE NULL
#define KCDS_SKIPLIST_MAX_LVL 24

// Node unlink statuses for find_pred
enum kcds_unlink { KCDS_FORCE_UNLINK, KCDS_ASSIST_UNLINK, KCDS_DONT_UNLINK };

struct kcds_skiplist_node {
	u64 key;
	void *value;
	u32 height;
	struct kcds_skiplist_node *removed_link;
	size_t next[]; // array of markable pointer
};

struct kcds_skiplist {
	struct kcds_skiplist_node *head;
	atomic64_t max_lvl; // max historic number of levels
	u64 last_key;
	atomic64_t removed_stack_head;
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
 * !Note: uses find_preds underneath, does not unlink the nodes.
 *
 * @param sl - skiplist to search in
 * @param key - key
 *
 * @return node on success, NULL on fail
 */
struct kcds_skiplist_node *kcds_skiplist_find_node(struct kcds_skiplist *sl, u64 key);

/**
 * Frees the allocated resources of skiplist.
 * Deallocates the cache mem by:
 * - iterating through the general skiplist structure
 * - iterating through the removed stack
 * - freeing the guards
 *
 * @param sl - skiplist structure
 * @param node_cache
 * @param value_cache
 *
 * @return void
 */
void kcds_skiplist_free(struct kcds_skiplist *sl, struct kmem_cache *node_cache, struct kmem_cache *value_cache);

/**
 * Inserts node with key-value data into the skiplist.
 *
 * @param sl - skiplist structure
 * @param key - key
 * @param value - pointer to struct (value) stored under the key
 * @param node_cache
 * @param value_cache
 *
 * @return inserted node on success, NULL on fail
 */
struct kcds_skiplist_node *kcds_skiplist_insert(struct kcds_skiplist *sl, u64 key, void *value, struct kmem_cache *node_cache, struct kmem_cache *value_cache);

/**
 * Logically removes the node from the structure.
 * Memory reclamation (physical remove) is made by addding the node to the removed stack
 * and future kcds_skiplist_free call.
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
