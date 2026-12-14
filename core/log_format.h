// core/log_format.h - log text for the safety events and status (core 0 only).
#ifndef SE_LOG_FORMAT_H
#define SE_LOG_FORMAT_H

#include <stddef.h>
#include <stdint.h>
#include "core/config.h"
#include "core/monitor.h"
#include "core/types.h"
#include "core/zone.h"

namespace se {

// Log line for an event, e.g.
//   "[   12.345678] TRIP over-limit pos=200001"
//   "[   12.345678] TRIP ext-fault (ext-timeout) pos=150000"
//   "[   12.345678] ack rejected: over-limit pos=200001"
//   "[   12.345678] POS above 2048 pos=2050"
//   "[   12.345678] POS back at or below 2032 pos=2000"
size_t FormatEvent(const MonitorEvent &e, char *buf, size_t cap);

// Boot line of the zone build (spec zone-inhibit, "Boot log"), e.g.
//   "ZONE map 540x90 @1.0deg sha=3f9c0a12b7d4e855"
// with " HASH MISMATCH: the board stays tripped" appended if the start-up
// check failed.
size_t FormatZoneMapLine(const ZoneMap *m, bool hashOk, char *buf, size_t cap);

// Periodic status line, e.g.
//   "[    5.000000] STATUS running pos=150000 yaw=+0.500000 pitch=+0.100000
//    ssi_bad=0 ext_rej=0 cyc_max=42us"
// A manual-elevation build (elManual) appends " el_src=manual" to the zone tail.
// A switchable build (extSwitchable) appends " ext_src=sim" or " ext_src=real"
// (from s.extSim) at the very end.
size_t FormatStatus(const StatusSnapshot &s, uint64_t nowUs, char *buf, size_t cap,
                    bool elManual = cfg::EL_SOURCE_MANUAL, bool extSwitchable = cfg::EXT_SWITCHABLE);

// Log line for a tolerance set request that passed authentication, e.g.
//   "[   12.345678] TOL 0.100000 -> 0.050000 rad (gen 1) from 192.168.2.44"
//   "[   12.345678] TOL request 0.200000 rad from 192.168.2.44 not applied: running (active 0.100000)"
size_t FormatTolChange(uint64_t timeUs, uint32_t requestedUrad, const TolChange &c,
                       const uint8_t ip[4], char *buf, size_t cap);

// Manual elevation build (add-manual-elevation-test-input). Boot warning:
//   "TEST BUILD: elevation is manual (start +45.000 deg, slew 30.000 deg/s)"
size_t FormatTestBuildLine(int32_t startMdeg, int32_t slewMdegPerMs, char *buf, size_t cap);
// A target request that passed authentication, e.g.
//   "[   12.345678] TESTEL target=+30.000 gen=1 from 192.168.2.44"
//   "[   12.345678] TESTEL request +95.000 from 192.168.2.44 not applied: out-of-bounds (target +30.000)"
size_t FormatTestEl(uint64_t timeUs, TolResult r, int32_t requestedMdeg, int32_t targetMdeg,
                    uint32_t generation, const uint8_t ip[4], char *buf, size_t cap);

// Switchable external encoder (add-switchable-ext-source). Boot warning:
//   "BENCH BUILD: external encoder switchable (boot source sim)"
size_t FormatExtSwitchBootLine(uint8_t bootSource, char *buf, size_t cap);
// A source request that passed authentication, e.g.
//   "[   12.345678] EXTSRC source=sim gen=1 from 192.168.2.44"
//   "[   12.345678] EXTSRC refused: running source=real from 192.168.2.44"
//   "[   12.345678] EXTSRC refused: out-of-bounds source=real from 192.168.2.44"
size_t FormatExtSource(uint64_t timeUs, TolResult r, uint8_t source, uint32_t generation,
                       const uint8_t ip[4], char *buf, size_t cap);

} // namespace se

#endif
