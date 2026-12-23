/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef RBTREE_H
#define RBTREE_H

// JUST STABS, AS LONG AS NO LOCK-FREE RBTREE IS FOUND

#include <linux/rbtree.h>
#include <linux/types.h>

struct kcds_rbtree_node {
	struct rb_node node;
	u64 key;
	void *value;
};

struct kcds_rbtree {
	struct rb_root root;
	u64 node_num;
	//struct kcds_rbtree_node *last_el; can be added in future
};

/**
 * Initialises a new tree with RB_ROOT.
 *
 * @param void
 *
 * @return rbtree structure
 */
struct kcds_rbtree *kcds_rbtree_init(void);

/**
 * Frees all the RB tree structure.
 * Iterates in postorder and deallocates all the nodes and their data.
 *
 * @param rbt - rb tree structure
 *
 * @return void
 */
void kcds_rbtree_free(struct kcds_rbtree *rbt);

/**
 * Adds key-value pair into rb tree structure.
 * For better description - see __rbtree_underlying_insert.
 *
 * @param key - key
 * @param value -  pointer to structure (value) stored under the key
 *
 * @return void
 */
void kcds_rbtree_add(struct kcds_rbtree *rbt, u64 key, void *value);

/**
 * Removes the node from the rb tree structure.
 *
 * @param rbt - rb tree structure
 * @param key - key
 *
 * @return void
 * !Note: in case of successfull remove - deallocates the mem.
 */
void kcds_rbtree_remove(struct kcds_rbtree *rbt, u64 key);

/**
 * Searches for node in general rb tree structure.
 * For better description - see __rbtree_underlying_search.
 *
 * @param rbt - rb tree structure
 * @param key - key.
 *
 * @return node on success, NULL on fail
 */
struct kcds_rbtree_node *kcds_rbtree_find_node(struct kcds_rbtree *rbt, u64 key);

/**
 * Searches for node with greatest key smaller then provided one.
 *
 * @param rbt - rb tree structure
 * @param key - key
 * @param prev_key - pointer to prev_key mem
 *
 * @return NULL on fail, node on success
 */
struct kcds_rbtree_node *kcds_rbtree_prev(struct kcds_rbtree *rbt, u64 key, u64 *prev_key);

/**
 * Simply gets the last node by iterating the right side of the tree.
 * !Note: in case it overloads the general performance
 * - it can be optimised by adding pointer to last el into the rbtree structure.
 *
 * @param rbt - rb tree structure
 *
 * @return NULL on fail, node on success
 */
struct kcds_rbtree_node *kcds_rbtree_last(struct kcds_rbtree *rbt);

#endif
