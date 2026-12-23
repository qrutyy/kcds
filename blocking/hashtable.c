// SPDX-License-Identifier: GPL-2.0-or-later

#include <linux/hashtable.h>
#include "hashtable.h"
#include <linux/slab.h>

struct kcds_hashtable *kcds_hashtable_init(struct kmem_cache *node_cache)
{
	BUG_ON(!node_cache);

	struct kcds_hashtable *hash_table = NULL;
	struct kcds_hash_el *last_hel = NULL;

	hash_table = kzalloc(sizeof(struct kcds_hashtable), GFP_KERNEL);
	last_hel = kzalloc(sizeof(struct kcds_hash_el), GFP_KERNEL);
	hash_table->last_el = last_hel;
	if (!hash_table)
		return NULL;

	hash_init(hash_table->head);
	return hash_table;
}

struct kcds_hash_el *kcds_hashtable_insert(struct kcds_hashtable *ht, u64 key, void *value, struct kmem_cache *node_cache, struct kmem_cache *value_cache)
{
	BUG_ON(!ht || !node_cache || !value_cache);

	struct kcds_hash_el *el = NULL;

	el = kzalloc(sizeof(struct kcds_hash_el), GFP_KERNEL); // #TODO fix mem error, handle outside.
	if (!el) {
		pr_err("Hashtable: mem err\n");
		return NULL;
	}

	el->key = key;
	el->value = value;

	hlist_add_head(&el->node, &ht->head[hash_min(KCDS_HASHTABLE_BUCKET_NUM, KCDS_HASHTABLE_MAP_BITS)]);

	ht->max_bck_num = KCDS_HASHTABLE_BUCKET_NUM;
	if (ht->last_el->key < key)
		ht->last_el = el;
	return el;
}

void kcds_hashtable_free(struct kcds_hashtable *ht, struct kmem_cache *node_cache, struct kmem_cache *value_cache)
{
	// TODO: fix deallocation
	BUG_ON(!ht || !node_cache || !value_cache);

	s32 bckt_iter = 0;
	struct kcds_hash_el *el = NULL;
	struct hlist_node *tmp = NULL;

	hash_for_each_safe(ht->head, bckt_iter, tmp, el, node) {
		if (el) {
			hash_del(&el->node);
			kfree(el);
		}
	}
	kfree(ht->last_el);
	kfree(ht);
}

struct kcds_hash_el *kcds_hashtable_find_node(struct kcds_hashtable *ht, u64 key)
{
	BUG_ON(!ht);

	struct kcds_hash_el *el = NULL;

	pr_debug("Hashtable: bucket_val %llu", KCDS_HASHTABLE_BUCKET_NUM);

	hlist_for_each_entry(el, &ht->head[hash_min(KCDS_HASHTABLE_BUCKET_NUM, KCDS_HASHTABLE_MAP_BITS)], node)
		if (el != NULL && el->key == key)
			return el;

	return NULL;
}

struct kcds_hash_el *kcds_hashtable_prev(struct kcds_hashtable *ht, u64 key, u64 *prev_key)
{
	BUG_ON(!ht);

	struct kcds_hash_el *prev_max_node = kzalloc(sizeof(struct kcds_hash_el), GFP_KERNEL);
	struct kcds_hash_el *el = NULL;

	hlist_for_each_entry(el, &ht->head[hash_min(KCDS_HASHTABLE_BUCKET_NUM, KCDS_HASHTABLE_MAP_BITS)], node) {
		if (el && el->key <= key && el->key > prev_max_node->key)
			prev_max_node = el;
	}

	if (prev_max_node->key == 0) {
		pr_debug("Hashtable: Element with  is in the prev bucket\n");
		// mb execute recursively key + mb_size
		hlist_for_each_entry(el, &ht->head[hash_min(min(KCDS_HASHTABLE_BUCKET_NUM - 1, ht->max_bck_num), KCDS_HASHTABLE_MAP_BITS)], node) {
			if (el && el->key <= key && el->key > prev_max_node->key)
				prev_max_node = el;
			pr_debug("Hashtable: prev el key = %llu\n", el->key);
		}
		if (prev_max_node->key == 0)
			return NULL;
	}
	pr_debug("Hashtable: Element with prev key - el key=%llu, val=%p\n", prev_max_node->key, prev_max_node->value);

	*prev_key = prev_max_node->key;
	return prev_max_node;
}

void kcds_hashtable_remove(struct kcds_hashtable *ht, u64 key, struct kmem_cache *value_cache)
{
	BUG_ON(!ht || !value_cache);

	struct hlist_node *ht_node = NULL;

	ht_node = &kcds_hashtable_find_node(ht, key)->node;
	hash_del(ht_node);
}

bool kcds_hashtable_is_empty(struct kcds_hashtable *ht)
{
	BUG_ON(!ht);
	return hash_empty(ht->head);
}
