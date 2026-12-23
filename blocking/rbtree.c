// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Originail author: Egor Shalashnov @egshnov
 *
 * Modified by Mikhail Gavrilenko on 14.11.24
 * Changes: rename functions/types, add get_last and get_prev methods
 * + some style + refactor and NULL initialisation.
 */

#include <linux/slab.h>
#include <linux/string.h>
#include <linux/types.h>
#include "rbtree.h"

static struct kcds_rbtree_node *create_rbtree_node(u64 key, void **value)
{
	struct kcds_rbtree_node *node = NULL;

	node = kzalloc(sizeof(struct kcds_rbtree_node), GFP_KERNEL);
	if (!node)
		return NULL;
	node->key = key;
	node->value = value;

	return node;
}

static void free_rbtree_node(struct kcds_rbtree_node *node)
{
	kfree(node->value);
	kfree(node);
}

static s32 compare_keys(u64 lkey, u64 rkey)
{
	if (!(lkey && rkey))
		return -2;
	return lkey < rkey ? -1 : (lkey == rkey ? 0 : 1);
}

static struct kcds_rbtree_node *__rbtree_underlying_search(struct rb_root *root, u64 key)
{
	BUG_ON(!root);
	struct rb_node *node = NULL;

	node = root->rb_node;

	while (node) {
		struct kcds_rbtree_node *data = container_of(node, struct kcds_rbtree_node, node);
		s32 result = compare_keys(key, data->key);

		if (result == -2)
			return NULL;

		if (result < 0)
			node = node->rb_left;

		else if (result > 0)
			node = node->rb_right;
		else
			return data;
	}

	return NULL;
}

static s32 __rbtree_underlying_insert(struct rb_root *root, u64 key, void *value)
{
	BUG_ON(!root);

	bool overwrite = false;
	struct rb_node **new = NULL;
	struct rb_node *parent = NULL;
	struct kcds_rbtree_node *data = NULL;
	struct kcds_rbtree_node *this = NULL;
	s32 result = 0;

	new = &(root->rb_node);
	parent = NULL;

	while (*new) {
		this = container_of(*new, struct kcds_rbtree_node, node);

		result = compare_keys(key, this->key);
		parent = *new;

		if (result < 0) {
			new = &((*new)->rb_left);
		} else if (result > 0) {
			new = &((*new)->rb_right);
		} else {
			overwrite = true;
			this->value = value;
			return 0;
		}
	}

	if (!overwrite) {
		data = create_rbtree_node(key, value);
		if (!data)
			goto no_mem;
		rb_link_node(&data->node, parent, new);
		rb_insert_color(&data->node, root);
	}
	return sizeof(struct kcds_rbtree_node);

no_mem:
	return -ENOMEM;
}

struct kcds_rbtree *kcds_rbtree_init(void)
{
	struct kcds_rbtree *new_tree = NULL;

	new_tree = kzalloc(sizeof(struct kcds_rbtree), GFP_KERNEL);
	if (!new_tree)
		return NULL;

	new_tree->root = RB_ROOT;
	new_tree->node_num = 0;
	return new_tree;
}

void kcds_rbtree_free(struct kcds_rbtree *rbt)
{
	if (!rbt)
		return;

	struct kcds_rbtree_node *pos, *node = NULL;

	rbtree_postorder_for_each_entry_safe (pos, node, &(rbt->root), node)
		free_rbtree_node(pos);

	kfree(rbt);
}

void kcds_rbtree_remove(struct kcds_rbtree *rbt, u64 key)
{
	BUG_ON(!rbt);

	struct kcds_rbtree_node *data = NULL;

	data = __rbtree_underlying_search(&(rbt->root), key);
	if (data == NULL)
		return;
	if (data) {
		rb_erase(&(data->node), &(rbt->root));
		free_rbtree_node(data);
	}
	rbt->node_num--;
}

void kcds_rbtree_add(struct kcds_rbtree *rbt, u64 key, void *value)
{
	BUG_ON(!rbt);

	__rbtree_underlying_insert(&(rbt->root), key, value);
	rbt->node_num++;
}

struct kcds_rbtree_node *kcds_rbtree_find_node(struct kcds_rbtree *rbt, u64 key)
{
	BUG_ON(!rbt);

	struct kcds_rbtree_node *target = NULL;

	target = __rbtree_underlying_search(&(rbt->root), key);
	return target;
}

struct kcds_rbtree_node *kcds_rbtree_last(struct kcds_rbtree *rbt)
{
	BUG_ON(!rbt);

	struct rb_root root = rbt->root;
	struct rb_node *node = root.rb_node;

	if (!node)
		return NULL;

	if (!(node->rb_left && node->rb_right))
		return NULL;

	struct kcds_rbtree_node *data = container_of(node, struct kcds_rbtree_node, node);
	if (!(data->key && data->value))
		return NULL;

	while (node) {
		if (node->rb_right)
			node = node->rb_right;
		else
			break;
	}

	return container_of(node, struct kcds_rbtree_node, node);
}

struct kcds_rbtree_node *kcds_rbtree_prev(struct kcds_rbtree *rbt, u64 key, u64 *prev_key)
{
	BUG_ON(!rbt);

	struct kcds_rbtree_node *curr = NULL;
	struct rb_root root = rbt->root;

	curr = __rbtree_underlying_search(&root, key);
	if (!curr) {
		struct rb_node *ancestor = root.rb_node;
		struct kcds_rbtree_node *prev = NULL;

		while (ancestor) {
			struct kcds_rbtree_node *ancestor_data = container_of(ancestor, struct kcds_rbtree_node, node);

			if (compare_keys(ancestor_data->key, key) < 0) {
				prev = ancestor_data;
				ancestor = ancestor->rb_right;
			} else {
				ancestor = ancestor->rb_left;
			}
		}
		*prev_key = prev->key;
		return prev;
	}

	struct rb_node *node = &curr->node;

	if (node) {
		node = node->rb_left;
		while (node && node->rb_right)
			node = node->rb_right;
		curr = container_of(node, struct kcds_rbtree_node, node);
		*prev_key = curr->key;
		return curr;
	}

	return NULL;
}
