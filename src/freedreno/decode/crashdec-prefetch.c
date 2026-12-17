/*
 * Copyright © 2022 Google, Inc.
 * Copyright © 2022 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

#include "util/macros.h"
#include "crashdec.h"
#include "cffdec.h"

#define MAX_PREFETCH_IBS 4

/* CP_INDIRECT_BUFFER contains an optimization to read ahead and start
 * fetching up to 3 subsequent CP_INDIRECT_BUFFER contents into the ROQ before
 * starting to execute the current IB. This effectively combines them into one
 * CP_INDIRECT_BUFFER. The result is that if the ROQ is fast enough and
 * prefetches some of the extra IBs before the first IB finishes, the ROQ may
 * be in a different IB than the CP is processing. That is, normally we'd have
 * a situation like this:
 *
 *    CP_INDIRECT_BUFFER
 *       ...
 *       CP_FOO <- PFP/SQE is reading from here
 *       ...
 *       CP_BAR <- ROQ has prefetched up to here
 *
 * where CP_IB*_BASE and CP_IB*_REM_SIZE point to CP_BAR and the difference
 * between CP_FOO and CP_BAR is given by CP_ROQ_AVAIL_IBn::REM, but instead we
 * may get a situation like this:
 *
 *   CP_INDIRECT_BUFFER
 *      ...
 *      CP_FOO <- PFP/SQE is reading here
 *      ...
 *   CP_INDIRECT_BUFFER
 *      ...
 *      CP_BAR <- ROQ has prefetched up to here
 *
 * in this case, the "rem" we get with CP_ROQ_AVAIL_IBn::REM added will be
 * larger than the size of the second IB, indicating that we need to back up
 * to the IB before it. This can theoretically even happen recursively with
 * IB2:
 *
 * CP_INDIRECT_BUFFER:
 *    ...
 *    CP_INDIRECT_BUFFER:
 *       ...
 *       CP_FOO <- PFP/SQE IB2 is reading here
 *       ...
 * CP_INDIRECT_BUFFER:
 *    CP_INDIRECT_BUFFER:
 *       ...
 *       CP_BAR <- ROQ IB2 has prefetched up to here
 *       ...
 * CP_BAZ <- PFP/SQE IB1 is reading here
 *
 * Here the ROQ has prefetched the second IB1, then when processing the IB2 at
 * the end of the first IB1 it peeks ahead in ROQ and sees another IB2 right
 * afterward in the second IB1 and starts prefetching that too, so that the
 * ROQ is in a different IB1 *and* IB2 from the CP.
 *
 * To account for this when locating the position that the SQE was at in the
 * cmdstream at the time of the crash, we do a pre-pass scanning the
 * CP_INDIRECT_BUFFER packets, keeping a history of previous IB's so that we
 * can backtrack (because CP_IBn_BASE can be several IB's ahead of SQE).  Once
 * we find the IB1 position that is being read into ROQ, we backtrack until
 * we find the IB1 position that SQE is at, and (roughly) repeat the process
 * in IB2.  This has one calculation in that we need to start scanning for the
 * CP_INDIRECT_BUFFER to IB2 from before the detected IB1 position.
 */

struct ib {
   uint64_t ibaddr;
   uint32_t ibsize;
};

struct ib_prefetch_state {
   struct ib history[MAX_PREFETCH_IBS];
   unsigned num, next;

   /* IB index + rem we currently believe the crash is in. We may update this
    * as we back up, sometimes recursively!
    */
   unsigned crash_ib, crash_rem;
};

struct prefetch_state {
   struct ib_prefetch_state states[3];
};

static void
push_ib(struct ib_prefetch_state *s, struct ib *ib)
{
   s->history[s->next++ % ARRAY_SIZE(s->history)] = *ib;
   s->num = MIN2(s->num + 1, ARRAY_SIZE(s->history));
}

static struct ib *
get_ib(struct ib_prefetch_state *s, int n)
{
   if ((n >= s->num) || (n < 0))
      return NULL;
   int idx = s->next - (s->num - n);
   return &s->history[idx % ARRAY_SIZE(s->history)];
}

static void
reset_state(struct ib_prefetch_state *s)
{
   s->num = s->next = 0;
}

static bool
backup_state(struct prefetch_state *state, int lvl, unsigned dwords)
{
   struct ib_prefetch_state *s = &state->states[lvl];
   struct ib *ib = get_ib(s, s->crash_ib);

   s->crash_rem += dwords;

   while (s->crash_rem > ib->ibsize) {
      if (s->crash_ib == 0)
         return false;
      s->crash_rem -= ib->ibsize;
      s->crash_ib--;
      ib = get_ib(s, s->crash_ib);

      /* We backed into the previous IB so have to recursively back up the
       * parent state.
       */
      assert(lvl > 0);
      if (!backup_state(state, lvl - 1, 4 /* dwords per CP_INDIRECT_BUFFER */))
         return false;
   }

   return true;
}


/**
 * Once we have processed IB(lvl-1) up to where the SQE was, work backwards to
 * find the SQE position in IB(lvl).
 */
static bool
reverse_prefetch(struct prefetch_state *s, int lvl)
{
   int n;

   /* If the crash happens in IB2, but IB1 has a sequence of CP_INDIRECT_BUFFER's
    * then IB1 could actually be further ahead than IB2, ie:
    *
    *    IB1:CP_INDIRECT_BUFFER
    *        IB2: .. crash somewhere in here ..
    *    IB1:CP_INDIRECT_BUFFER
    *    IB1:CP_INDIRECT_BUFFER  <-- detected IB1 position
    *
    * This is because SQE has pushed IBs onto the queue that ROQ has not yet
    * read. Back up until we find an IB address matching what ROQ is
    * processing. This assumes that we don't repeat the same IB in a
    * sequence of IBs, which is a fair assumption with current drivers.
    */
   for (n = s->states[lvl].num - 1; n >= 0; n--) {
      struct ib *ib = get_ib(&s->states[lvl], n);
      if (ib->ibaddr == options.ibs[lvl].base)
         break;
      if (!backup_state(s, lvl - 1, 4 /* dwords per CP_INDIRECT_BUFFER */))
         return false;
   }

   /* return if we couldn't find the matching IB. */
   if (n == -1)
      return false;

   s->states[lvl].crash_ib = n;
   s->states[lvl].crash_rem = 0;
   return backup_state(s, lvl, options.ibs[lvl].rem);
}

/**
 * Scan cmdstream looking for CP_INDIRECT_BUFFER packets, tracking history
 * of consecutive CP_INDIRECT_BUFFER packets.
 */
static void
scan_cmdstream(struct ib_prefetch_state *s, const uint32_t *dwords,
               uint32_t sizedwords)
{
   int dwords_left = sizedwords;
   uint32_t count = 0; /* dword count including packet header */
   uint32_t val;

   while (dwords_left > 0) {
      if (pkt_is_opcode(dwords[0], &val, &count)) {
         if (!strcmp(pktname(val), "CP_INDIRECT_BUFFER")) {
            uint64_t ibaddr;
            uint32_t ibsize;

            parse_cp_indirect(&dwords[1], count - 1, &ibaddr, &ibsize);
            push_ib(s, &(struct ib){ ibaddr, ibsize });

            goto next_pkt;
         }
      } else if (pkt_is_regwrite(dwords[0], &val, &count)) {
      } else {
         count = find_next_packet(dwords, dwords_left);
      }

      /* prefetch only happens across consecutive CP_INDIRECT_BUFFER, so
       * any other packet resets the state:
       */
      reset_state(s);

next_pkt:
      dwords += count;
      dwords_left -= count;
   }
}

/* Given prefetch state for IB(lvl), scan for a sequence of IBs up to where
 * the SQE reached and then backtrack to figure out where the SQE reached for
 * IB(lvl+1).
 */
static bool
scan_prefetch(struct prefetch_state *s, int lvl)
{
   for (int n = 0; n <= s->states[lvl].crash_ib; n++) {
      struct ib *ib = get_ib(&s->states[lvl], n);
      const uint32_t *ibaddr = hostptr(ib->ibaddr);
      if (!ibaddr)
         return false;

      uint32_t size = ib->ibsize -
         (n == s->states[lvl].crash_ib ? s->states[lvl].crash_rem : 0);

      scan_cmdstream(&s->states[lvl + 1], ibaddr, size);
   }

   return reverse_prefetch(s, lvl + 1);
}

void
handle_prefetch(const uint32_t *dwords, uint32_t sizedwords)
{
   struct prefetch_state state = {};

   /* If the GPU crashed in RB, skip processing IB1 */
   if (!options.ibs[1].rem)
      return;

   /* leave states[0].crash_ib and states[0].crash_rem at 0 - we pretend there
    * is a single fake "IB" in RB.
    */
   push_ib(&state.states[0], &(struct ib){ 0 /* unused */, sizedwords });

   scan_cmdstream(&state.states[1], dwords, sizedwords);

   if (!reverse_prefetch(&state, 1))
      return;

   /* If the gpu crashed in IB1, we can skip the rest: */
   if (options.ibs[2].rem) {
      if (!scan_prefetch(&state, 1))
         return;

      struct ib *ib2 = get_ib(&state.states[2], state.states[2].crash_ib);
      options.ibs[2].base = ib2->ibaddr;
      options.ibs[2].rem = state.states[2].crash_rem;
      options.ibs[2].crash_found = true;
   }

   struct ib *ib1 = get_ib(&state.states[1], state.states[1].crash_ib);
   options.ibs[1].base = ib1->ibaddr;
   options.ibs[1].rem = state.states[1].crash_rem;
   options.ibs[1].crash_found = true;
}
