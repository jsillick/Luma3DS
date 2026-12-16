// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C"
{
#endif

/*
    DS local wireless between two consoles over the home network ("DS link").

    A DS game plays locally with other consoles over the radio of the DS: one parent sends beacons with its game
    information, children join it and then the parent and the children exchange one MP frame each per picture. While
    remote input uses the Wi-Fi chip, that radio can't be used, so the game's wireless manager is answered by us
    (game_wm.c) and everything goes over UDP to the other consoles that run this, as melonDS does between emulators.

    This part only carries the messages and remembers who is where, so it can be tested on a PC. The core side calls
    dsLinkHandle() for received UDP and dsLinkTick() regularly. The game side (game_wm.c) uses the rest. Like game_net.c
    there is only one writer and one reader for each queue and the core side never waits for the game side.

    Wire format, all little endian, UDP port DS_LINK_PORT:
      0  "DSL" and the version
      4  u8  type (DsLinkType)
      5  u8  AID of the sender: 0 for the parent
      6  u16 sequence number (MP: the MP sequence the message belongs to)
      8  u32 GGID of the game (the game's own ID for local play)
      12 u16 TGID of the parent's session
      14 u16 size of the data
      16 data
    ANNOUNCE is a broadcast. The rest goes straight to the address of the console it's for.
*/

#define DS_LINK_PORT          (4952u)
#define DS_LINK_HEADER_SIZE   (16u)
#define DS_LINK_MAX_DATA      (512u)  // The most a game can send in one MP frame.
#define DS_LINK_MAX_INFO      (128u)  // Game information in beacons.
#define DS_LINK_MAX_PARENTS   (4u)
#define DS_LINK_MAX_PEERS     (16u)
#define DS_LINK_RX_SLOTS      (8u)    // Must be powers of 2.
#define DS_LINK_TX_SLOTS      (8u)
#define DS_LINK_ANNOUNCE_MS   (100u)  // Like the beacons of most games.
#define DS_LINK_PARENT_MAX_AGE_MS (3000u)

typedef enum
{
	DS_LINK_ANNOUNCE = 1, // Parent, to everybody: data is DsLinkAnnounce and the game information.
	DS_LINK_JOIN     = 2, // Child to parent.
	DS_LINK_ACCEPT   = 3, // Parent to child, with the AID of the child.
	DS_LINK_REFUSE   = 4, // Parent to child.
	DS_LINK_LEAVE    = 5, // Either way.
	DS_LINK_MP       = 6, // Parent to children: the parent's MP data.
	DS_LINK_REPLY    = 7  // Child to parent: the child's answer to an MP frame.
} DsLinkType;

// Data of ANNOUNCE before the game information.
#define DS_LINK_ANNOUNCE_SIZE (4u)
typedef struct
{
	u16 channel;    // The game's channel. Only for showing it to the game: we don't use the radio.
	u8 maxChildren;
	u8 flags;       // DS_LINK_FLAG_*.
} DsLinkAnnounce;

#define DS_LINK_FLAG_ENTRY  BIT(0) // Takes new children.

// A parent that another console announced.
typedef struct
{
	u8 mac[6];      // Of its Wi-Fi chip, which its game also uses.
	u16 channel;
	u32 ggid;
	u16 tgid;
	u8 maxChildren;
	u8 flags;
	u16 infoSize;
	u16 ageMs;      // Since its last announcement.
	u8 info[DS_LINK_MAX_INFO];
} DsLinkParent;

// A received message, for the game side.
typedef struct
{
	u8 type;        // DsLinkType.
	u8 aid;
	u16 seq;
	u32 ggid;
	u16 tgid;
	u16 size;
	u8 src[6];
	u8 data[DS_LINK_MAX_DATA];
} DsLinkMsg;

typedef struct
{
	u32 received;   // Valid messages.
	u32 sent;
	u32 rxDropped;  // The game side didn't take them fast enough.
	u32 txDropped;  // Queue full or nobody known at that address.
	u32 invalid;    // Broken or of another version.
} DsLinkStats;

// ---- Core side ----

// Our MAC address, so we ignore our own broadcasts. Also after each new connection.
void dsLinkStart(const u8 mac[6]);

// Received UDP for DS_LINK_PORT, also broadcasts.
void dsLinkHandle(const u8 srcMac[6], const u8 srcIp[4], const u8 *const data, const u32 size);

// Sends what the game side queued and the announcements. Ages the parents.
void dsLinkTick(const u32 ms);

// ---- Game side ----

// Starts or changes our announcements as parent. info: the game information of the beacons.
void dsLinkSetAnnounce(const u32 ggid, const u16 tgid, const DsLinkAnnounce *const announce, const void *const info,
                       const u32 infoSize);
void dsLinkStopAnnounce(void);

// Copies the parents that other consoles announced. Returns how many. Returns 0 if the core is just changing them.
u32 dsLinkGetParents(DsLinkParent *const out, const u32 max);

// Queues a message for the console with this MAC address. False if the queue is full or the data is too big.
bool dsLinkQueue(const u8 dst[6], const DsLinkType type, const u8 aid, const u16 seq, const u32 ggid, const u16 tgid,
                 const void *const data, const u32 size);

// The oldest received message or NULL. Valid until dsLinkPop().
const DsLinkMsg* dsLinkPeek(void);
void dsLinkPop(void);

// Stops announcing and drops received messages, for example when the game ends local play.
void dsLinkReset(void);

const DsLinkStats* dsLinkGetStats(void);

// ---- For the tests and the core: the encoding. ----

// Writes a message into out, which must have room for DS_LINK_HEADER_SIZE + size. Returns its size.
u32 dsLinkEncode(u8 *const out, const DsLinkType type, const u8 aid, const u16 seq, const u32 ggid, const u16 tgid,
                 const void *const data, const u32 size);

// Checks a received message and fills the header part of msg. Returns a pointer to its data or NULL.
const u8* dsLinkDecode(const u8 *const in, const u32 size, DsLinkMsg *const msg);

// Sends UDP to one address. The core sets it to netSendUdp(). For the tests.
typedef void (*DsLinkSendFunc)(const u8 dstMac[6], const u8 dstIp[4], const u16 port, const void *const data,
                               const u32 size);
void dsLinkSetSend(const DsLinkSendFunc send);

#ifdef __cplusplus
} // extern "C"
#endif
