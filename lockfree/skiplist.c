// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Last modified by Mikhail Gavrilenko on 11.03.25
 * Changes:
 * Add remove, get_last, get_prev methods
 * Fixed some issues with remove. Modified the KCDS_SKIPLIST_TAIL_VALUE and data types that
 * appear in structur. Implement lock-free concurrency. (@chen--oRanGe)
 *
 * Added safe memory reclamation based on a lock-free stack.
 */

#include "skiplist.h"
#include <linux/random.h>
#include <linux/atomic.h>
#include "marked_pointers.h"
#include "atomic_ops.h"

#define GET_NODE(x) ((struct kcds_skiplist_node *)(x))
// cleans the pointer from the mark
#define STRIP_MARK(x) ((struct kcds_skiplist_node *)KCDS_STRIP_TAG((x), 0x1))
// check marked_pointers if you are confused

/**
 * Adds the node to removed stack by replacing the head with the node.
 * It is used only inside the kcds_skiplist_remove function to decrease possible corruption cases.
 * Theorethically - it can be used in lookup, when the physical help/unlink happens, but thats a Jimmy Neutron's task.
 *
 * !Note: uses s64, bc of the atomic64_t removed_stack_head. We provide atomic head update.
 * Its the only one for multiple threads, so it can be accessed from multiple threads at one time.
 *
 * @param list - general list structure
 * @param node - node to removed node
 *
 * @return void
 */
static void add_to_removed_stack(struct kcds_skiplist *sl, struct kcds_skiplist_node *node)
{
	BUG_ON(!sl);

	s64 old_head = 0;
	s64 current_head_val = 0;
	s64 new_head = (s64)node;

	if (!node)
		return;

	old_head = KCDS_ATOMIC_LREAD(&sl->removed_stack_head);

	do {
		node->removed_link = (struct kcds_skiplist_node *)old_head; // Set next pointer
		current_head_val = KCDS_ATOMIC_LCAS(&sl->removed_stack_head, old_head, new_head);

		if (current_head_val == old_head)
			break; // Success

		old_head = current_head_val;

	} while (true);

	pr_debug("Pushed node %p with key %llu", node, node->key);
}

/**
 * Generates random level for inserting the node.
 * Generator is based on rand + ammount of trailing zero's. It can have a pretty
 * bad behaviour in terms of speed. Can be changed to some easier-to-compute
 * pseudo gen.
 *
 * Uses atomic increment for setting up the max_lvl variable.
 */
static s32 random_levels(struct kcds_skiplist *sl)
{
	BUG_ON(!sl);

	u32 r = get_random_u32();
	s32 trail_zeros = __builtin_ctz(r);
	s32 levels = (trail_zeros / 2);

	if (levels == 0)
		return 1;
	if (levels > KCDS_SKIPLIST_MAX_LVL)
		levels = KCDS_SKIPLIST_MAX_LVL;
	if (levels > KCDS_ATOMIC_LREAD(&sl->max_lvl)) {
		KCDS_ATOMIC_INC(&sl->max_lvl);
		levels = KCDS_ATOMIC_LREAD(&sl->max_lvl);
		pr_debug("Skiplist(random_levels): increased high water mark to %d\n", levels);
	}

	return levels;
}

/**
 * Allocates memory per node.
 * In our case - node is a tower. Node's next - is an array of next nodes.
 * - !size_t array for safe pointer storage.
 */
static struct kcds_skiplist_node *node_alloc(u64 key, void *value, s32 height, struct kmem_cache *node_cache)
{
	BUG_ON(height <= 0 || height > KCDS_SKIPLIST_MAX_LVL || !node_cache);
	struct kcds_skiplist_node *node = NULL;

	node = kmem_cache_zalloc(node_cache, GFP_KERNEL);
	if (!node)
		goto alloc_fail;

	node->key = key;
	node->value = value;
	node->height = height;
	node->removed_link = NULL;

	return node;

alloc_fail:
	kfree(node);
	return NULL;
}

struct kcds_skiplist *kcds_skiplist_init(struct kmem_cache *node_cache)
{
	BUG_ON(!node_cache);
	struct kcds_skiplist *sl = NULL;

	sl = kzalloc(sizeof(struct kcds_skiplist), GFP_KERNEL);
	if (!sl)
		goto alloc_fail;

	atomic64_set(&sl->max_lvl, 1);
	atomic64_set(&sl->removed_stack_head, 0);
	sl->head = node_alloc(KCDS_SKIPLIST_HEAD_KEY, KCDS_SKIPLIST_HEAD_VALUE, KCDS_SKIPLIST_MAX_LVL, node_cache);

	return sl;

alloc_fail:
	kfree(sl);
	return NULL;
}

void kcds_skiplist_free(struct kcds_skiplist *sl, struct kmem_cache *node_cache, struct kmem_cache *value_cache)
{
	BUG_ON(!value_cache || !node_cache || !sl);

	struct kcds_skiplist_node *node = NULL;
	struct kcds_skiplist_node *next = NULL;
	struct kcds_skiplist_node *removed_node_head = NULL;

	node = GET_NODE(sl->head->next[0]);
	while (node) {
		next = STRIP_MARK(node->next[0]);
		if (node->value) {
			kmem_cache_free(value_cache, node->value);
		}
		kmem_cache_free(node_cache, node);
		node = next;
	}

	removed_node_head = (struct kcds_skiplist_node *)KCDS_ATOMIC_LSWAP(&sl->removed_stack_head, 0);

	pr_debug("Freeing nodes from the removed stack...\n");
	node = removed_node_head;
	while (node) {
		next = node->removed_link;

		if (node->value) {
			pr_info("Freeing removed node %p (key %lld)\n", node, node->key);
			kmem_cache_free(value_cache, node->value);
		}
		kmem_cache_free(node_cache, node);
		node = next;
	}
	pr_debug("Finished freeing nodes from removed stack.\n");

	if (sl->head) {
		pr_debug("Freeing head node %p\n", sl->head);
		if (sl->head->value)
			kmem_cache_free(value_cache, sl->head->value);
		kmem_cache_free(node_cache, sl->head);
		sl->head = NULL;
	}

	pr_debug("Freeing skiplist structure %p\n", sl);
	kfree(sl);
	pr_debug("Skiplist cleanup finished.\n");

	kmem_cache_destroy(node_cache);
	pr_info("Skiplist: Destroyed node_cache\n");
}

bool kcds_skiplist_is_empty(struct kcds_skiplist *sl)
{
	BUG_ON(!sl);
	return sl->head->next[0] == 0;
}

/**
 * The `find_preds` function searches for nodes in a skiplist that precede and
 * follow a node with a given key, traversing levels from top to bottom. If a
 * node is logically removed (marked), it is either skipped (with `KCDS_DONT_UNLINK`)
 * or physically removed (with `unlink`). For each node, its key is checked, and
 * if it matches the target key, the node is returned. If the node is not found,
 * `NULL` is returned, and the place for inserting a new node is stored in the
 * `preds` and `succs` arrays.
 */
static struct kcds_skiplist_node *find_preds(struct kcds_skiplist_node **preds, struct kcds_skiplist_node **succs, s32 n, struct kcds_skiplist *sl,
					u64 key, enum kcds_unlink unlink)
{
	struct kcds_skiplist_node *pred = NULL;
	struct kcds_skiplist_node *node = NULL;
	int d = -1;
	size_t next, other = 0;

	pred = sl->head;
	pr_debug("find_preds: searching for key %lld in skiplist (head: %p, max_lvl: %lld)\n", key, pred, KCDS_ATOMIC_LREAD(&sl->max_lvl));

	// Traverse the levels of sl from the top level to the bottom
	for (ssize_t level = KCDS_ATOMIC_LREAD(&sl->max_lvl) - 1; level >= 0; --level) {
		if (!pred) {
			pr_debug("find_preds: pred is NULL at level %ld\n", level);
			BUG();
		}
		if (level > pred->height)
			continue;

		next = pred->next[level];
		pr_debug("Level %zd: pred = %p, next = %zx\n", level, pred, next);

		if (next == 0 && level >= n)
			continue;

		if (KCDS_HAS_MARK(next)) {
			pr_debug("Level %zd: encountered marked node %p, retrying\n", level, GET_NODE(next));
			BUG_ON(!(level == pred->height - 1 || KCDS_HAS_MARK(pred->next[level + 1])));
			// Retry, because next is about to be removed (ftm is logically removed)
			return find_preds(preds, succs, n, sl, key, unlink);
		}

		node = GET_NODE(next);
		while (node != NULL && level < node->height && node->height <= KCDS_SKIPLIST_MAX_LVL) {
			next = node->next[level];
			// A tag means a node is logically removed but not physically unlinked yet
			while (KCDS_HAS_MARK(next)) {
				if (unlink == KCDS_DONT_UNLINK) {
					// Skip over logically removed nodes and remove the marks
					node = STRIP_MARK(next);
					pr_debug("Skipping marked node: now at %p\n", node);
					if (node == NULL)
						break;
					next = node->next[level];
				} else {
					// Unlink logically removed nodes.
					pr_debug("Unlinking node: pred = %p, node = %p, new_next = %p\n", pred, node, STRIP_MARK(next));
					other = KCDS_SYNC_LCAS(&pred->next[level], (size_t)node, STRIP_MARK(next));
					if (other == (size_t)node) {
						node = STRIP_MARK(next);
					} else {
						if (KCDS_HAS_MARK(other)) {
							pr_debug("CAS failed due to marked node, retrying");
							return find_preds(preds, succs, n, sl, key, unlink);
						}
						node = GET_NODE(other);
						pr_debug("Level %zd(mark): GET_NODE(%zx) returned node = %p\n", level, next, node);
					}
					next = (node != NULL) ? node->next[level] : 0;
				}
			}
			if (node == NULL) {
				pr_debug("cringe\n");
				break;
			}

			d = node->key - key;
			if (d > 0) {
				pr_debug("Breaking loop: found node with key %lld > %lld\n", node->key, key);
				break;
			}

			if (d == 0) {
				pr_debug("Key match found at node %p\n", node);
				break;
			}

			pred = node;
			node = GET_NODE(next);
		}

		if (level < n) {
			if (preds != NULL) {
				pr_debug("ADDED PRED = %p\n", pred);
				preds[level] = pred;
			}
			if (succs != NULL)
				succs[level] = node;
		}
	}

	if (d == 0) {
		pr_debug("find_preds: found matching node %p in skiplist, pred is %p\n", node, pred);
		return node;
	}

	pr_debug("find_preds: key %lld NOT FOUND (pred = %p, pred_key = %lld), returning NULL\n", key, pred, pred ? pred->key : -1);
	return NULL;
}

struct kcds_skiplist_node *kcds_skiplist_find_node(struct kcds_skiplist *sl, u64 key)
{
	struct kcds_skiplist_node *node = NULL;

	node = find_preds(NULL, NULL, 0, sl, key, KCDS_DONT_UNLINK);
	if (!node)
		pr_debug("Skiplist(sl_lookup): no node in the skiplist matched the key");

	return node;
}

/**
 * Gets last node just by iterating at the level 0.
 * If some node has mark -> remove the mark and skip it.
 */
u64 kcds_skiplist_last(struct kcds_skiplist *sl)
{
	BUG_ON(!sl);
	return sl->last_key;
}

static void *update_node(struct kcds_skiplist_node *node, void *new_val)
{
	void *old_val = NULL;

	old_val = node->value;

	// If the node's value is 0 it means another thread removed the node out from under us.
	if (!old_val) {
		pr_debug("Skiplist(update_node): lost a race to another thread removing the node. retry");
		return NULL;
	}

	/** Use a CAS and not a SWAP. If the CAS fails it means another thread removed the node or updated its value.
	  * If another thread removed the node but it is not unlinked yet and we used a SWAP, we could replace 0 with our value.
	  * Then another thread that is updating the value could think it succeeded and return our value even though it should return 0.
	  */
	if (old_val == KCDS_SYNC_LCAS(&node->value, old_val, new_val)) {
		pr_debug("Skilist(update_node): the CAS succeeded. updated the value of the node\n");
		return old_val;
	}
	pr_debug("Skiplist(update_node): lost a race. the CAS failed. another thread changed the node's value");

	return update_node(node, new_val); // tail call (retry)
}

struct kcds_skiplist_node *kcds_skiplist_insert(struct kcds_skiplist *sl, u64 key, void *value, struct kmem_cache *node_cache,
				      struct kmem_cache *value_cache)
{
	pr_debug("Skiplist(insert): key %lld skiplist %p\n", key, sl);
	pr_debug("Skiplist(insert): new value %p\n", value);
	BUG_ON(!value);

	struct kcds_skiplist_node *preds[KCDS_SKIPLIST_MAX_LVL];
	struct kcds_skiplist_node *nexts[KCDS_SKIPLIST_MAX_LVL];
	struct kcds_skiplist_node *new_node = NULL;
	struct kcds_skiplist_node *old_node = NULL;
	struct kcds_skiplist_node *pred = NULL;
	void *ret_val = NULL;
	size_t other, old_next, next = 0;
	s32 n;

	if (key > sl->last_key)
		sl->last_key = key;
	pr_debug("last: %lld\n", sl->last_key);

	n = random_levels(sl);
	old_node = find_preds(preds, nexts, n, sl, key, KCDS_ASSIST_UNLINK);

	// If there is already an node in the skiplist that matches the key just update its value.
	if (old_node != NULL) {
		ret_val = update_node(old_node, value);
		if (IS_ERR(ret_val)) {
			if (PTR_ERR(ret_val) == -EAGAIN) {
				pr_debug("Skiplist(insert): update_node failed CAS for key %lld, retrying insert.\n", key);
				return kcds_skiplist_insert(sl, key, value, node_cache, value_cache); // tail call
			} else {
				pr_warn("Skiplist(insert): update_node returned unexpected error %ld for key %lld\n", PTR_ERR(ret_val),
					key);
				return ret_val;
			}
		} else if (ret_val == NULL) {
			pr_debug("Skiplist(insert): update_node returned NULL for key %lld (node likely removed), retrying insert.\n", key);
			return kcds_skiplist_insert(sl, key, value, node_cache, value_cache); // tail call
		} else {
			pr_debug("Skiplist(insert): Successfully updated node %p (key %lld). Old value was %p.\n", old_node, key, ret_val);

			if (value_cache) {
				kmem_cache_free(value_cache, ret_val);
			} else {
				pr_warn("Skiplist(insert): value_cache is NULL, cannot free old value %p - LEAKING MEMORY\n",
					ret_val);
			}

			return 0;
		}
	}

	pr_debug("Skiplist(insert): attempting to insert a new node between %p and %p, height %d\n", preds[0], nexts[0], n);

	new_node = node_alloc(key, value, n, node_cache);
	if (!(new_node && new_node->value))
		goto mem_err;

	// Set new_node's next pointers to their proper values
	//	next = new_node->next[0] = (size_t)nexts[0];
	for (size_t level = 0; level < new_node->height; ++level) {
		new_node->next[level] = (size_t)nexts[level];
		pr_debug("Skiplist(insert):assigning new %p at level %zd\n", nexts[level], level);
	}

	/** Link new_node into sl from the bottom level up.
	  * After new_node is inserted into the bottom level it is officially part of the skiplist.
	  * Can lead to bugs i guess...
	  */
	pred = (struct kcds_skiplist_node *)preds[0];
	next = (size_t)nexts[0];
	new_node->next[0] = (size_t)next;

	pr_debug("Before cas: next = %zx, new_node = %p\n", next, new_node);
	other = KCDS_SYNC_LCAS(&pred->next[0], next,
			  new_node); // does it change only the lower one?
	if (other != next) {
		pr_debug("Skiplist(insert): failed to change pred's link: expected %zx found %zx\n", next, other);
		kfree(new_node);
		return kcds_skiplist_insert(sl, key, value, node_cache, value_cache); // retry
	}
	pr_debug("Skiplist(insert): other = %zx new_node = %p next = %zx, pred = %p\n", other, new_node, next, pred);
	pr_debug("Skiplist(insert): successfully inserted a new node %p at the bottom level\n", new_node);
	pr_debug("Skiplist(insert): pred[0] = %p, pred[1] = %p\n", preds[0], preds[1]);
	pr_debug("Skiplist(insert): pred->next[0] = %zx, pred->next[1] = %zx\n", (&pred[1])->next[0], (&pred[1])->next[1]);

	// Basically - link the prev nodes, that were found in find_preds with
	// the new "nexts".
	BUG_ON(new_node->height > KCDS_SKIPLIST_MAX_LVL);
	for (size_t level = 1; level < new_node->height; ++level) {
		pr_debug("Skiplist(insert): inserting the new node %p at level %ld\n", new_node, level);
		do {
			pred = preds[level];
			next = (size_t)nexts[level];
			BUG_ON(!(new_node->next[level] == (size_t)nexts[level] || new_node->next[level] == KCDS_MARK_NODE(nexts[level])));
			pr_debug("Skiplist(insert): attempting to insert the new node between %p and %p\n", pred, nexts[level]);

			other = KCDS_SYNC_LCAS(&pred->next[level], next, new_node);
			/** despite other info, ibm sets the return as "initial value of the
			  * variable that __p points to successfully linked new_node with
			  * prev at the current level */
			if (other == next)
				break;

			pr_debug("Skiplist(insert): lost a race. failed to "
				 "change pred's link. expected %p found %ld\n",
				 nexts[level], other);

			// Find new_node's new preds and nexts. (retry the insertion)
			find_preds(preds, nexts, new_node->height, sl, key, KCDS_ASSIST_UNLINK);

			for (size_t i = level; i < new_node->height; ++i) {
				old_next = new_node->next[i];
				if ((size_t)nexts[i] == old_next)
					continue;

				/** Update new_node's inconsistent next pointer before trying again. Use a CAS so if another
				  * thread is trying to remove the new node concurrently we do not stomp on the mark it
				  * places on the node. */
				pr_debug("Skiplist(insert): attempting to update "
					 "the new node's link from %ld to %p\n",
					 old_next, nexts[i]);
				other = KCDS_SYNC_LCAS(&new_node->next[i], old_next, nexts[i]);
				BUG_ON(!(other == old_next || other == KCDS_MARK_NODE(old_next)));

				// If another thread is removing this node we
				// can stop linking it into to skiplist
				if (KCDS_HAS_MARK(other)) {
					find_preds(NULL, NULL, 0, sl, key,
						   KCDS_FORCE_UNLINK); // see comment below
					return 0;
				}
			}
		} while (1);
	}

	/** In case another thread was in the process of removing the new_node while we were added it,
	 * we have to make sure it is completely unlinked before we return.
	 * We might have lost a race and inserted the new node at some level after the other thread
	 * thought it was fully removed.
	 * That is a problem because once a thread thinks it completely unlinks a node it queues it to be freed */
	if (KCDS_HAS_MARK(new_node->next[new_node->height - 1])) {
		find_preds(NULL, NULL, 0, sl, key, KCDS_FORCE_UNLINK);
	}

	return 0;

mem_err:
	pr_warn("Failed to allocate node, retrying\n");
	return kcds_skiplist_insert(sl, key, value, node_cache, value_cache);
}

void kcds_skiplist_remove(struct kcds_skiplist *sl, u64 key, struct kmem_cache *value_cache)
{
	struct kcds_skiplist_node *preds[KCDS_SKIPLIST_MAX_LVL];
	struct kcds_skiplist_node *node = NULL;
	size_t old_next = 0;
	void *val = 0;
	ssize_t level = 0;
	pr_debug("Skiplist(remove): removing node with key %lld from skiplist %p\n", key, sl);

	node = find_preds(preds, NULL, KCDS_ATOMIC_LREAD(&sl->max_lvl), sl, key, KCDS_ASSIST_UNLINK);
	if (node == NULL) {
		pr_debug("Skiplist(remove: remove failed, an node with a matching key does not exist in the skiplist");
		return;
	}

	/** Mark <node> at each level of sl from the top down.
	  * If multiple threads try to concurrently remove the same node only one of them should succeed.
	  * Marking the bottom level establishes which of them succeeds.
	  */
	old_next = 0;
	for (level = node->height - 1; level >= 0; --level) {
		ssize_t next = 0;
		old_next = node->next[level];
		do {
			pr_debug("Skiplist(remove): marking node at level %ld (next %ld)\n", level, old_next);
			next = old_next;
			old_next = KCDS_SYNC_LCAS(&node->next[level], next, KCDS_MARK_NODE((struct kcds_skiplist_node *)next));

			if (KCDS_HAS_MARK(old_next)) {
				pr_debug("Skiplist(remove): %p is already marked for removal by another thread (next %ld)\n", node,
					 old_next);
				if (level == 0)
					return;
				break;
			}
		} while (next != old_next); // loop is necessary, bc CAS can fail
	}

	/* Atomically swap out the node's value in case another thread is updating the node while we are removing it.
	  * This establishes which operation occurs first logically, the update or the remove.
	  */
	val = KCDS_SYNC_LSWAP(&node->value, 0);
	pr_debug("Skiplist(remove): replaced node %p's value with 0\n", node);

	add_to_removed_stack(sl, node);
	// unlink the node
	find_preds(NULL, NULL, 0, sl, key, KCDS_FORCE_UNLINK);
	if (val)
		kmem_cache_free(value_cache, val);

	return;
}
struct kcds_skiplist_node *kcds_skiplist_prev(struct kcds_skiplist *sl, u64 key, u64 *prev_key)
{
	struct kcds_skiplist_node *pred = sl->head;
	struct kcds_skiplist_node *node = NULL;
	size_t next;

	for (ssize_t level = KCDS_ATOMIC_LREAD(&sl->max_lvl) - 1; level >= 0; --level) {
		while (1) {
			next = pred->next[level];
			node = GET_NODE(next);

			if (!node || node->key >= key)
				break;

			pred = node;
		}
	}

	if (pred == sl->head)
		return NULL;

	if (prev_key)
		*prev_key = pred->key;
	return pred;
}
