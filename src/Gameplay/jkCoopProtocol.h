#ifndef JK_COOP_PROTOCOL_H
#define JK_COOP_PROTOCOL_H

// This is independent of the regular multiplayer netcode. The relay queries,
// JKCP header, guest sync, script authority and DSS_COOP_* layout must agree.
// v1 was the first desktop campaign. In v2, 0x4359 is SHOW and SEEN is 0x435d.
#define JK_COOP_PROTOCOL_VERSION (2u)

#endif
