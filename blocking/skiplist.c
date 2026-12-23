// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Originail author: Daniel Vlasenco @spisladqo
 *
 * Modified by Mikhail Gavrilenko on 11.03.25
 * Changes: add remove, get_last, get_prev methods
 * Fixed some issues with remove. Modified the KCDS_SKIPLIST_TAIL_VALUE and data types that appear in structur.
 * Add var initialisation and BUG_ON's. Change kmalloc/kzalloc allocations to kmem_cache usage.
 */

#include "skiplist.h"

static void free_node_full(struct kcds_skiplist_node *node, struct kmem_cache *node_cache)
{
	struct kcds_skiplist_node *temp = NULL;

	while (node) {
		temp = node->lower;
		kmem_cache_free(node_cache, node);
		node = temp;
	}
	return;
}

static struct kcds_skiplist_node *create_node_tall(u64 key, void **value, s32 h, struct kmem_cache *node_cache)
{
	BUG_ON(!node_cache);

	struct kcds_skiplist_node *last = NULL;
	struct kcds_skiplist_node *curr = NULL;
	s32 curr_h = 0;

	last = NULL;
	for (curr_h = 0; curr_h < h; ++curr_h) {
		curr = kmem_cache_zalloc(node_cache, GFP_KERNEL);
		if (!curr)
			goto alloc_fail;

		curr->key = key;
		curr->value = value;
		curr->lower = last;
		last = curr;
	}

	return curr;

alloc_fail:
	free_node_full(last, node_cache);
	return NULL;
}

static inline struct kcds_skiplist_node *create_node(u64 key, void *value, struct kmem_cache *node_cache)
{
	return create_node_tall(key, value, 1, node_cache);
}

struct kcds_skiplist *kcds_skiplist_init(struct kmem_cache *node_cache)
{
	BUG_ON(!node_cache);

	struct kcds_skiplist *sl = NULL;
	struct kcds_skiplist_node *head = NULL;
	struct kcds_skiplist_node *tail = NULL;

	sl = kzalloc(sizeof(*sl), GFP_KERNEL);
	head = create_node(KCDS_SKIPLIST_HEAD_KEY, KCDS_SKIPLIST_HEAD_VALUE, node_cache);
	tail = create_node(KCDS_SKIPLIST_TAIL_KEY, KCDS_SKIPLIST_TAIL_VALUE, node_cache);
	if (!sl || !head || !tail)
		goto alloc_fail;

	sl->head = head;
	sl->head_lvl = 0;
	sl->max_lvl = KCDS_SKIPLIST_MAX_LVL;
	head->next = tail;

	return sl;

alloc_fail:
	kfree(sl);
	kfree(head);
	kfree(tail);
	return NULL;
}

struct kcds_skiplist_node *kcds_skiplist_find_node(struct kcds_skiplist *sl, u64 key)
{
	BUG_ON(!sl);
	struct kcds_skiplist_node *curr = sl->head;

	while (curr) {
		if (curr->next->key == key)
			return curr->next;
		else if (curr->next && curr->next->key && curr->next->key < key)
			curr = curr->next;
		else
			curr = curr->lower;
	}

	return NULL;
}

static s32 move_head_and_tail_up(struct kcds_skiplist *sl, int lvls_up, struct kmem_cache *node_cache)
{
	BUG_ON(!sl || !node_cache);
	struct kcds_skiplist_node *head_ext = NULL;
	struct kcds_skiplist_node *tail_ext = NULL;
	struct kcds_skiplist_node *curr = NULL;
	struct kcds_skiplist_node *temp = NULL;

	head_ext = create_node_tall(KCDS_SKIPLIST_HEAD_KEY, KCDS_SKIPLIST_HEAD_VALUE, lvls_up, node_cache);
	tail_ext = create_node_tall(KCDS_SKIPLIST_TAIL_KEY, KCDS_SKIPLIST_TAIL_VALUE, lvls_up, node_cache);

	if (!head_ext || !tail_ext)
		goto alloc_fail;

	curr = head_ext;
	temp = tail_ext;
	while (curr && temp) {
		curr->next = temp;
		if (!curr->lower || !temp->lower)
			break;

		curr = curr->lower;
		temp = temp->lower;
	}

	curr->lower = sl->head;
	temp->lower = kcds_skiplist_find_node(sl, KCDS_SKIPLIST_TAIL_KEY);
	sl->head = head_ext;

	return 0;

alloc_fail:
	free_node_full(head_ext, node_cache);
	free_node_full(tail_ext, node_cache);

	return -ENOMEM;
}

static s32 move_up_if_lvl_nex(struct kcds_skiplist *sl, int lvl, struct kmem_cache *node_cache)
{
	BUG_ON(!sl);
	u32 diff = 0;
	s32 ret = 0;

	if (lvl <= sl->head_lvl || lvl > sl->max_lvl)
		return 0;

	diff = lvl - sl->head_lvl;
	ret = move_head_and_tail_up(sl, diff, node_cache);
	if (ret) {
		pr_err("Skiplist: failed to move head and tail up\n");
		return ret;
	}
	sl->head_lvl = lvl;

	return 0;
}

static inline s32 flip_coin(void)
{
	return get_random_u8() % 2;
}

static s32 get_random_lvl(int max)
{
	s32 lvl = 0;

	while ((lvl < max) && flip_coin())
		lvl++;

	return lvl;
}

static void get_prev_nodes(u64 key, struct kcds_skiplist *sl, struct kcds_skiplist_node **buf, s32 lvl)
{
	BUG_ON(!sl); // mb check the buf

	struct kcds_skiplist_node *curr = NULL;
	s32 curr_lvl = 0;

	curr = sl->head;
	curr_lvl = sl->head_lvl;
	while (curr && curr_lvl >= 0) {
		if (curr->next->key < key) {
			curr = curr->next;
		} else {
			if (curr_lvl <= lvl)
				buf[curr_lvl] = curr;
			--curr_lvl;
			curr = curr->lower;
		}
	}
}

static struct kcds_skiplist_node *skiplist_insert_at_lvl(u64 key, void *value, struct kcds_skiplist *sl, s32 lvl, struct kmem_cache *node_cache)
{
	BUG_ON(!sl);

	struct kcds_skiplist_node *prev[KCDS_SKIPLIST_MAX_LVL + 1];
	struct kcds_skiplist_node *new = NULL;
	struct kcds_skiplist_node *temp = NULL;
	s32 i = 0;

	get_prev_nodes(key, sl, prev, lvl);
	temp = NULL;
	for (i = 0; i <= lvl; ++i) {
		new = create_node(key, value, node_cache);
		if (!new)
			goto fail;
		new->next = prev[i]->next;
		new->lower = temp;
		prev[i]->next = new;
		temp = new;
	}

	return new;
fail:
	for (i = i - 1; i >= 0; --i) {
		new = prev[i]->next;
		prev[i]->next = new->next;
		kfree(new);
	}

	return ERR_PTR(-ENOMEM);
}

struct kcds_skiplist_node *kcds_skiplist_insert(struct kcds_skiplist *sl, u64 key, void *value, struct kmem_cache *node_cache, struct kmem_cache *value_cache)
{
	BUG_ON(!sl || !node_cache);
	struct kcds_skiplist_node *old = NULL;
	struct kcds_skiplist_node *new = NULL;
	s32 lvl = 0;
	s32 err = 0;

	old = kcds_skiplist_find_node(sl, key);
	if (old)
		return old;

	lvl = get_random_lvl(sl->max_lvl);
	err = move_up_if_lvl_nex(sl, lvl, node_cache);
	if (err)
		goto fail;

	new = skiplist_insert_at_lvl(key, value, sl, lvl, node_cache);
	if (IS_ERR(new))
		goto fail;

	return new;

fail:
	return ERR_PTR(err);
}

void kcds_skiplist_free(struct kcds_skiplist *sl, struct kmem_cache *node_cache, struct kmem_cache *value_cache)
{
	BUG_ON(!sl || !node_cache);
	struct kcds_skiplist_node *curr = NULL;
	struct kcds_skiplist_node *next = NULL;
	struct kcds_skiplist_node *tofree = NULL;
	struct kcds_skiplist_node *tofree_stack[KCDS_SKIPLIST_MAX_LVL + 1];
	s32 stack_i = 0;

	if (!sl)
		return;

	stack_i = 0;
	tofree_stack[stack_i++] = sl->head;

	while (stack_i > 0 && tofree_stack[stack_i]) {
		tofree = tofree_stack[stack_i];

		curr = tofree;
		while (curr) {
			next = curr->next;
			if (!next)
				break;

			if (next->key < tofree_stack[stack_i]->key)
				tofree_stack[++stack_i] = next;

			curr = curr->lower;
		}

		free_node_full(tofree, node_cache);
		tofree_stack[stack_i--] = NULL;
	}

	kfree(sl);
}

void kcds_skiplist_print(struct kcds_skiplist *sl)
{
	BUG_ON(!sl);

	struct kcds_skiplist_node *curr = NULL;
	struct kcds_skiplist_node *head = NULL;

	head = sl->head;
	while (head) {
		curr = head;
		while (curr) {
			if (curr->key == KCDS_SKIPLIST_HEAD_KEY && curr->value == KCDS_SKIPLIST_HEAD_VALUE)
				pr_cont("head->");
			else if (curr->key == KCDS_SKIPLIST_TAIL_KEY && curr->value == KCDS_SKIPLIST_TAIL_VALUE)
				pr_cont("tail->");
			else
				pr_cont("(%llu-%p)->", curr->key, curr->value);

			curr = curr->next;
		}
		pr_cont("\n");
		head = head->lower;
	}
}

void kcds_skiplist_remove(struct kcds_skiplist *sl, u64 key, struct kmem_cache *value_cache)
{
	BUG_ON(!sl);

	if (!(sl && sl->head))
		return;

	struct kcds_skiplist_node *curr = sl->head;
	struct kcds_skiplist_node *prev[KCDS_SKIPLIST_MAX_LVL + 1];
	s32 i;

	for (i = sl->head_lvl; i >= 0; --i) {
		while (curr->next && curr->next->key < key)
			curr = curr->next;

		prev[i] = curr;

		if (curr->lower)
			curr = curr->lower;
	}

	curr = prev[0]->next;

	if (curr && curr->key == key) {
		for (i = 0; i <= sl->head_lvl; ++i) {
			if (prev[i]->next == curr)
				prev[i]->next = curr->next;
			curr = prev[i]->next;
		}

		while (sl->head_lvl > 0 && !sl->head->next) {
			struct kcds_skiplist_node *old_head = sl->head;

			sl->head = sl->head->lower;
			kfree(old_head);
			--sl->head_lvl;
		}

		return;
	}
}

u64 kcds_skiplist_last(struct kcds_skiplist *sl)
{
	BUG_ON(!sl);

	struct kcds_skiplist_node *curr = sl->head;

	while (curr->lower)
		curr = curr->lower;

	while (curr->next && curr->next->key && curr->next->key != KCDS_SKIPLIST_TAIL_KEY)
		curr = curr->next;

	return curr->key;
}

struct kcds_skiplist_node *kcds_skiplist_prev(struct kcds_skiplist *sl, u64 key, u64 *prev_key)
{
	BUG_ON(!sl);

	struct kcds_skiplist_node *curr = sl->head;

	while (curr) {
		while (curr->next && curr->next->key < key)
			curr = curr->next;

		if (!curr->lower) {
			*prev_key = curr->key;
			return curr;
		}

		curr = curr->lower;
	}

	return NULL;
}

inline bool kcds_skiplist_is_empty(struct kcds_skiplist *sl)
{
	BUG_ON(!sl);
	return sl->head_lvl == 0;
}
