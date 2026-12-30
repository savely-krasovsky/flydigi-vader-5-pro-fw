/* The circular lists that the drivers, the kernel and Bluetooth keep. */
#include "base/list.h"
#include <assert.h>
#include <stdio.h>

enum { ENTRIES = 4 };

static ListHead head, entries[ENTRIES];

static void fill(void)
{
    head.next = head.previous = &head;
    for (unsigned i = 0; i < ENTRIES; ++i)
        assert(list_link_tail(&entries[i], &head) == &entries[i]);
}

/* The links agree in both directions, and the list has these entries. */
static void expect(const unsigned *order, unsigned count)
{
    const ListHead *previous = &head;
    for (unsigned i = 0; i < count; ++i) {
        const ListHead *entry = previous->next;
        assert(entry == &entries[order[i]] && entry->previous == previous);
        previous = entry;
    }
    assert(previous->next == &head && head.previous == previous);
}

static void check_order(void)
{
    fill();
    expect((const unsigned[]){0, 1, 2, 3}, 4);
}

static void check_detach(void)
{
    fill();
    assert(list_detach(&entries[1]) == &entries[1]);
    expect((const unsigned[]){0, 2, 3}, 3);
    assert(entries[1].next == &entries[1] && entries[1].previous == &entries[1]);

    /* An entry that is in no list may be detached again. */
    list_detach(&entries[1]);
    expect((const unsigned[]){0, 2, 3}, 3);
    list_detach(&entries[0]);
    list_detach(&entries[3]);
    expect((const unsigned[]){2}, 1);
    list_detach(&entries[2]);
    expect(NULL, 0);
}

static void check_removal_in_a_loop(void)
{
    fill();
    unsigned visited = 0;
    LIST_FOR_EACH_SAFE(entry, &head)
    {
        assert(entry == &entries[visited++]);
        list_detach(entry);
        /* The memory of the entry may be gone before the next step. */
        entry->next = entry->previous = NULL;
    }
    assert(visited == ENTRIES);
    expect(NULL, 0);
}

int main(void)
{
    check_order();
    check_detach();
    check_removal_in_a_loop();
    puts("List order, detaching and removal in a loop passed");
}
