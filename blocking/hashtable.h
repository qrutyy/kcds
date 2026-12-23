/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef HASHTABLE_H
#define HASHTABLE_H

#include <linux/hashtable.h>
#include <linux/slab.h>

#define HT_MAP_BITS 7
#define CHUNK_SIZE (1024 * 2)
#define BUCKET_NUM ((u64)(key / (CHUNK_SIZE)))

struct hashtable {
	DECLARE_HASHTABLE(head, HT_MAP_BITS);
	struct hash_el *last_el;
	u8 max_bck_num;
};

struct hash_el {
	u64 key;
	void *value;
	struct hlist_node node;
};

/**
 * Simply initialises the hashtable and allocates guard nodes.
 *
 * @param node_cache - node cache ;)
 *
 * @return hashtable structure, NULL on error
 */
struct hashtable *hashtable_init(struct kmem_cache *node_cache);

/**
 * Inserts node with provided key-value pair into the hashtable.
 *
 * @param ht - hashtable structure
 * @param key - key
 * @param value - pointer to struct (value) stored under the key
 * @param node_cache
 * @param value_cache
 *
 * @return inserted node, NULL if:
 *  - if key == 0
 *  - if failed to insert key (check lf_list_add)
 */
struct hash_el *hashtable_insert(struct hashtable *hm, u64 key, void *value, struct kmem_cache *node_cache, struct kmem_cache *value_cache);

/**
 * Frees the allocated memory and caches.
 * Just iterates over the buckets and calls frees all the nodes.
 *
 * @param ht - hastable structure
 * @param node_cache - node cache
 * @param value_cache - value cache
 *
 * @return void
 */
void hashtable_free(struct hashtable *hm, struct kmem_cache *node_cache, struct kmem_cache *value_cache);

/**
 * Searches for node with provided key in the hashtable.
 *
 * @param ht - hastable structure
 * @param key - key
 *
 * @return node on success, NULL on fail
 */
struct hash_el *hashtable_find_node(struct hashtable *hm, u64 key);

/**
 * Searches for node with max key smaller than provided one.
 *
 * @param ht - hastable structure
 * @param key - key
 * @param prev_key - pointer to prev_key memory that will be changed
 *
 * @return prev_node on success, NULL on fail
 */
struct hash_el *hashtable_prev(struct hashtable *hm, u64 key, u64 *prev_key);

/**
 * Removes the node from the hashtable. Frees the node specific mem.
 *
 * @param ht - hashtable structure
 * @param key - key
 * @param value_cache - value cache (value is being freed right at the time node is being removed)
 *
 * @return void
 */
void hashtable_remove(struct hashtable *hm, u64 key, struct kmem_cache *value_cache);

// @return bool if empty
bool hashtable_is_empty(struct hashtable *ht);

#endif
