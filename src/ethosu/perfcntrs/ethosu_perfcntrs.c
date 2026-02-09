/*
 * Copyright © 2024 Raspberry Pi Ltd
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include "util/macros.h"
#include "util/ralloc.h"
#include "ethosu_perfcntrs.h"

static const struct ethosu_event u65_events[] = {
   {  17, "cycle" },
   {  32, "npu-idle" },
   {  33, "cc-stalled-on-blockdep" },
   {  34, "cc-stalled-on-shram-reconfig" },
   {  35, "npu-active" },
   {  48, "mac-active" },
   {  49, "mac-active-8bit" },
   {  50, "mac-active-16bit" },
   {  51, "mac-dpu-active" },
   {  52, "mac-stalled-by-wd-acc" },
   {  53, "mac-stalled-by-wd" },
   {  54, "mac-stalled-by-acc" },
   {  55, "mac-stalled-by-ib" },
   {  56, "mac-active-32bit" },
   {  57, "mac-stalled-by-int-w" },
   {  58, "mac-stalled-by-int-acc" },
   {  64, "ao-active" },
   {  65, "ao-active-8bit" },
   {  66, "ao-active-16bit" },
   {  67, "ao-stalled-by-ofmp-ob" },
   {  68, "ao-stalled-by-ofmp" },
   {  69, "ao-stalled-by-ob" },
   {  70, "ao-stalled-by-acc-ib" },
   {  71, "ao-stalled-by-acc" },
   {  72, "ao-stalled-by-ib" },
   {  80, "wd-active" },
   {  81, "wd-stalled" },
   {  82, "wd-stalled-by-ws" },
   {  83, "wd-stalled-by-wd-buf" },
   {  84, "wd-parse-active" },
   {  85, "wd-parse-stalled" },
   {  86, "wd-parse-stalled-in" },
   {  87, "wd-parse-stalled-out" },
   {  88, "wd-trans-ws" },
   {  89, "wd-trans-wb" },
   {  90, "wd-trans-dw0" },
   {  91, "wd-trans-dw1" },
   {  128, "axi0-rd-trans-accepted" },
   {  129, "axi0-rd-trans-completed" },
   {  130, "axi0-rd-data-beat-received" },
   {  131, "axi0-rd-tran-req-stalled" },
   {  132, "axi0-wr-trans-accepted" },
   {  133, "axi0-wr-trans-completed-m" },
   {  134, "axi0-wr-trans-completed-s" },
   {  135, "axi0-wr-data-beat-written" },
   {  136, "axi0-wr-tran-req-stalled" },
   {  137, "axi0-wr-data-beat-stalled" },
   {  140, "axi0-enabled-cycles" },
   {  142, "axi0-rd-stall-limit" },
   {  143, "axi0-wr-stall-limit" },
   {  160, "axi-latency-any" },
   {  161, "axi-latency-32" },
   {  162, "axi-latency-64" },
   {  163, "axi-latency-128" },
   {  164, "axi-latency-256" },
   {  165, "axi-latency-512" },
   {  166, "axi-latency-1024" },
   {  176, "ecc-dma" },
   {  177, "ecc-sb0" },
   {  384, "axi1-rd-trans-accepted" },
   {  385, "axi1-rd-trans-completed" },
   {  386, "axi1-rd-data-beat-received" },
   {  387, "axi1-rd-tran-req-stalled" },
   {  388, "axi1-wr-trans-accepted" },
   {  389, "axi1-wr-trans-completed-m" },
   {  390, "axi1-wr-trans-completed-s" },
   {  391, "axi1-wr-data-beat-written" },
   {  392, "axi1-wr-tran-req-stalled" },
   {  393, "axi1-wr-data-beat-stalled" },
   {  396, "axi1-enabled-cycles" },
   {  398, "axi1-rd-stall-limit" },
   {  399, "axi1-wr-stall-limit" },
   {  433, "ecc-sb1" },
};

static const struct ethosu_event u85_events[] = {
   { 17, "cycle" },
   { 32, "npu-idle" },
   { 33, "cc-stalled-on-blockdep" },
   { 35, "npu-active" },
   { 48, "mac-active" },
   { 51, "mac-dpu-active" },
   { 52, "mac-stalled-by-w-or-acc" },
   { 53, "mac-stalled-by-w" },
   { 54, "mac-stalled-by-acc" },
   { 55, "mac-stalled-by-ib" },
   { 64, "ao-active" },
   { 67, "ao-stalled-by-bs-or-ob" },
   { 68, "ao-stalled-by-bs" },
   { 69, "ao-stalled-by-ob" },
   { 70, "ao-stalled-by-ab-or-cb" },
   { 71, "ao-stalled-by-ab" },
   { 72, "ao-stalled-by-cb" },
   { 80, "wd-active" },
   { 81, "wd-stalled" },
   { 83, "wd-stalled-by-wd-buf" },
   { 84, "wd-stalled-by-ws-fc" },
   { 85, "wd-stalled-by-ws-tc" },
   { 89, "wd-trans-wblk" },
   { 90, "wd-trans-ws-fc" },
   { 91, "wd-trans-ws-tc" },
   { 96, "wd-stalled-by-ws-sc0" },
   { 97, "wd-stalled-by-ws-sc1" },
   { 98, "wd-stalled-by-ws-sc2" },
   { 99, "wd-stalled-by-ws-sc3" },
   { 100, "wd-parse-active-sc0" },
   { 101, "wd-parse-active-sc1" },
   { 102, "wd-parse-active-sc2" },
   { 103, "wd-parse-active-sc3" },
   { 104, "wd-parse-stall-sc0" },
   { 105, "wd-parse-stall-sc1" },
   { 106, "wd-parse-stall-sc2" },
   { 107, "wd-parse-stall-sc3" },
   { 108, "wd-parse-stall-in-sc0" },
   { 109, "wd-parse-stall-in-sc1" },
   { 110, "wd-parse-stall-in-sc2" },
   { 111, "wd-parse-stall-in-sc3" },
   { 112, "wd-parse-stall-out-sc0" },
   { 113, "wd-parse-stall-out-sc1" },
   { 114, "wd-parse-stall-out-sc2" },
   { 115, "wd-parse-stall-out-sc3" },
   { 116, "wd-trans-ws-sc0" },
   { 117, "wd-trans-ws-sc1" },
   { 118, "wd-trans-ws-sc2" },
   { 119, "wd-trans-ws-sc3" },
   { 120, "wd-trans-wb0" },
   { 121, "wd-trans-wb1" },
   { 122, "wd-trans-wb2" },
   { 123, "wd-trans-wb3" },
   { 128, "sram-rd-trans-accepted" },
   { 129, "sram-rd-trans-completed" },
   { 130, "sram-rd-data-beat-received" },
   { 131, "sram-rd-tran-req-stalled" },
   { 132, "sram-wr-trans-accepted" },
   { 133, "sram-wr-trans-completed-m" },
   { 134, "sram-wr-trans-completed-s" },
   { 135, "sram-wr-data-beat-written" },
   { 136, "sram-wr-tran-req-stalled" },
   { 137, "sram-wr-data-beat-stalled" },
   { 140, "sram-enabled-cycles" },
   { 142, "sram-rd-stall-limit" },
   { 143, "sram-wr-stall-limit" },
   { 160, "axi-latency-any" },
   { 161, "axi-latency-32" },
   { 162, "axi-latency-64" },
   { 163, "axi-latency-128" },
   { 164, "axi-latency-256" },
   { 165, "axi-latency-512" },
   { 166, "axi-latency-1024" },
   { 176, "ecc-dma" },
   { 177, "ecc-mac-ib" },
   { 178, "ecc-mac-ab" },
   { 179, "ecc-ao-cb" },
   { 180, "ecc-ao-ob" },
   { 181, "ecc-ao-lut" },
   { 384, "ext-rd-trans-accepted" },
   { 385, "ext-rd-trans-completed" },
   { 386, "ext-rd-data-beat-received" },
   { 387, "ext-rd-tran-req-stalled" },
   { 388, "ext-wr-trans-accepted" },
   { 389, "ext-wr-trans-completed-m" },
   { 390, "ext-wr-trans-completed-s" },
   { 391, "ext-wr-data-beat-written" },
   { 392, "ext-wr-tran-req-stalled" },
   { 393, "ext-wr-data-beat-stalled" },
   { 396, "ext-enabled-cycles" },
   { 398, "ext-rd-stall-limit" },
   { 399, "ext-wr-stall-limit" },
   { 512, "sram0-rd-trans-accepted" },
   { 513, "sram0-rd-trans-completed" },
   { 514, "sram0-rd-data-beat-received" },
   { 515, "sram0-rd-tran-req-stalled" },
   { 516, "sram0-wr-trans-accepted" },
   { 517, "sram0-wr-trans-completed-m" },
   { 518, "sram0-wr-trans-completed-s" },
   { 519, "sram0-wr-data-beat-written" },
   { 520, "sram0-wr-tran-req-stalled" },
   { 521, "sram0-wr-data-beat-stalled" },
   { 524, "sram0-enabled-cycles" },
   { 526, "sram0-rd-stall-limit" },
   { 527, "sram0-wr-stall-limit" },
   { 528, "sram1-rd-trans-accepted" },
   { 529, "sram1-rd-trans-completed" },
   { 530, "sram1-rd-data-beat-received" },
   { 531, "sram1-rd-tran-req-stalled" },
   { 532, "sram1-wr-trans-accepted" },
   { 533, "sram1-wr-trans-completed-m" },
   { 534, "sram1-wr-trans-completed-s" },
   { 535, "sram1-wr-data-beat-written" },
   { 536, "sram1-wr-tran-req-stalled" },
   { 537, "sram1-wr-data-beat-stalled" },
   { 540, "sram1-enabled-cycles" },
   { 542, "sram1-rd-stall-limit" },
   { 543, "sram1-wr-stall-limit" },
   { 544, "sram2-rd-trans-accepted" },
   { 545, "sram2-rd-trans-completed" },
   { 546, "sram2-rd-data-beat-received" },
   { 547, "sram2-rd-tran-req-stalled" },
   { 548, "sram2-wr-trans-accepted" },
   { 549, "sram2-wr-trans-completed-m" },
   { 550, "sram2-wr-trans-completed-s" },
   { 551, "sram2-wr-data-beat-written" },
   { 552, "sram2-wr-tran-req-stalled" },
   { 553, "sram2-wr-data-beat-stalled" },
   { 556, "sram2-enabled-cycles" },
   { 558, "sram2-rd-stall-limit" },
   { 559, "sram2-wr-stall-limit" },
   { 560, "sram3-rd-trans-accepted" },
   { 561, "sram3-rd-trans-completed" },
   { 562, "sram3-rd-data-beat-received" },
   { 563, "sram3-rd-tran-req-stalled" },
   { 564, "sram3-wr-trans-accepted" },
   { 565, "sram3-wr-trans-completed-m" },
   { 566, "sram3-wr-trans-completed-s" },
   { 567, "sram3-wr-data-beat-written" },
   { 568, "sram3-wr-tran-req-stalled" },
   { 569, "sram3-wr-data-beat-stalled" },
   { 572, "sram3-enabled-cycles" },
   { 574, "sram3-rd-stall-limit" },
   { 575, "sram3-wr-stall-limit" },
   { 640, "ext0-rd-trans-accepted" },
   { 641, "ext0-rd-trans-completed" },
   { 642, "ext0-rd-data-beat-received" },
   { 643, "ext0-rd-tran-req-stalled" },
   { 644, "ext0-wr-trans-accepted" },
   { 645, "ext0-wr-trans-completed-m" },
   { 646, "ext0-wr-trans-completed-s" },
   { 647, "ext0-wr-data-beat-written" },
   { 648, "ext0-wr-tran-req-stalled" },
   { 649, "ext0-wr-data-beat-stalled" },
   { 652, "ext0-enabled-cycles" },
   { 654, "ext0-rd-stall-limit" },
   { 655, "ext0-wr-stall-limit" },
   { 656, "ext1-rd-trans-accepted" },
   { 657, "ext1-rd-trans-completed" },
   { 658, "ext1-rd-data-beat-received" },
   { 659, "ext1-rd-tran-req-stalled" },
   { 660, "ext1-wr-trans-accepted" },
   { 661, "ext1-wr-trans-completed-m" },
   { 662, "ext1-wr-trans-completed-s" },
   { 663, "ext1-wr-data-beat-written" },
   { 664, "ext1-wr-tran-req-stalled" },
   { 665, "ext1-wr-data-beat-stalled" },
   { 668, "ext1-enabled-cycles" },
   { 670, "ext1-rd-stall-limit" },
   { 671, "ext1-wr-stall-limit" },
};

struct ethosu_perfcntrs *
ethosu_perfcntrs_init(int fd)
{
        struct ethosu_perfcntrs *perfcounters;
        const struct ethosu_event *events;
        unsigned num_events;
        

        perfcounters = rzalloc(NULL, struct ethosu_perfcntrs);
        if (!perfcounters)
                return NULL;

        perfcounters->name_table = _mesa_hash_table_create(NULL, _mesa_hash_string, _mesa_key_string_equal);
        if (!perfcounters->name_table) {
                ethosu_perfcntrs_fini(perfcounters);
                return NULL;
        }

        perfcounters->fd = fd;

        if (1) {
                events = u85_events;
                num_events = ARRAY_SIZE(u85_events);
        } else {
           events = u65_events;
           num_events = ARRAY_SIZE(u65_events);
        }
        
        /* pre-fill our array and hash_table */
        for (unsigned i = 0; i < num_events; i++)
                _mesa_hash_table_insert(perfcounters->name_table, events[i].name, (void *)&events[i]);

        return perfcounters;
}

void
ethosu_perfcntrs_fini(struct ethosu_perfcntrs *perfcounters)
{
        if (!perfcounters)
                return;

        _mesa_hash_table_destroy(perfcounters->name_table, NULL);
        ralloc_free(perfcounters);
}
