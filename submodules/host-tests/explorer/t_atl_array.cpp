/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     CAtlArray frees its memory when it is emptied and grows without a copy for every element
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <new>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static int Failures, Allocations, Blocks;
static bool OutOfMemory;

#define CHECK(Condition, ...) \
    do { if (!(Condition)) { Failures++; fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static void *
CountedAlloc(size_t Size)
{
    if (OutOfMemory)
        return NULL;
    Allocations++;
    Blocks++;
    return (malloc)(Size);
}

static void
CountedFree(void *Block)
{
    Blocks -= Block != NULL;
    (free)(Block);
}

#define _In_
#define _In_reads_(Count)
#define _Out_writes_all_(Count)
#define E_OUTOFMEMORY 0
#define ATLASSERT(Condition) CHECK(Condition, #Condition)
#define AtlThrow(Code) throw std::bad_alloc()
#define malloc(Size) CountedAlloc(Size)
#define free(Block) CountedFree(Block)

#include "atl_traits.inc"

template<typename T>
class CElementTraits : public CElementTraitsBase<T>
{
};

template<typename E, class ETraits = CElementTraits<E> >
#include "atl_array.inc"
#include "atl_array_methods.inc"

struct ELEMENT
{
    static int Alive;
    int Value;

    ELEMENT() : Value(-1) { Alive++; }
    ELEMENT(int Number) : Value(Number) { Alive++; }
    ELEMENT(const ELEMENT &Other) : Value(Other.Value) { Alive++; }
    ~ELEMENT() { Alive--; }
};

int ELEMENT::Alive;

static bool
Holds(CAtlArray<ELEMENT> &Array, int Count)
{
    for (int i = 0; i < Count; i++)
    {
        if (Array.GetData()[i].Value != i)
            return false;
    }
    return Array.GetCount() == (size_t)Count && ELEMENT::Alive == Count;
}

int main(void)
{
    {
        CAtlArray<ELEMENT> Array;

        for (int Pass = 0; Pass < 3; Pass++)
        {
            for (int i = 0; i < 10; i++)
                Array.Add(ELEMENT(i));
            CHECK(Holds(Array, 10) && Blocks == 1, "pass %d: %d elements in %d blocks", Pass, ELEMENT::Alive, Blocks);
            CHECK(Array.SetCount(0) && !Array.GetData() && !ELEMENT::Alive, "pass %d: %d elements outlive the array", Pass, ELEMENT::Alive);
            CHECK(!Blocks, "pass %d: emptying the array leaks %d blocks", Pass, Blocks);
        }

        Allocations = 0;
        for (int i = 0; i < 1000; i++)
            Array.Add(ELEMENT(i));
        CHECK(Holds(Array, 1000), "the elements did not survive the growth");
        CHECK(Allocations <= 24, "1000 elements took %d allocations", Allocations);

        CHECK(Array.SetCount(5) && Holds(Array, 5) && Blocks == 1, "shrinking lost elements");
        Allocations = 0;
        CHECK(Array.SetCount(900) && !Allocations && ELEMENT::Alive == 900, "growing within the capacity allocated");
        CHECK(Array.SetCount(5) && Holds(Array, 5), "shrinking again lost elements");

        OutOfMemory = true;
        CHECK(!Array.SetCount(100000) && Holds(Array, 5), "a failed growth changed the array");
        CHECK(!Array.SetCount((size_t)-1 / sizeof(ELEMENT) + 2) && Holds(Array, 5), "a size past the address space was accepted");
        OutOfMemory = false;
    }
    CHECK(!Blocks && !ELEMENT::Alive, "the destructor leaks %d blocks and %d elements", Blocks, ELEMENT::Alive);

    {
        CAtlArray<int> Array;

        Allocations = 0;
        CHECK(Array.SetCount(1, 100), "the array could not be sized");
        for (int i = 1; i < 200; i++)
            Array.Add(i);
        CHECK(Allocations == 2, "a growth of 100 took %d allocations for 200 elements", Allocations);
    }
    CHECK(!Blocks, "the array of integers leaks %d blocks", Blocks);
    printf("%d failures\n", Failures);
    return Failures != 0;
}
