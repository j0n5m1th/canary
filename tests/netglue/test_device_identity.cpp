// Several Boards on one robot (src/identity/device_identity.h): what each derives from the RP2350's
// unique id -- the device ID, the MAC, the link subnet and the topic names -- and the DHCP network
// candidate taking that subnet (src/network/network_candidates.cpp). Here rather than beside the
// other pure tests because the candidates are lwIP address types.
//
// The module keeps its identity in file statics, so the "never initialized" case runs first.

#include <cstdio>
#include <cstring>

#include "identity/device_identity.h"
#include "network/network_candidates.h"
#include "unity.h"

namespace {

// Two ids differing in one bit, as two chips of one batch might.
constexpr uint8_t kRawA[DEVICE_RAW_ID_BYTES] = {0xE6, 0x61, 0x38, 0x54, 0x83, 0x2F, 0x4A, 0x21};
constexpr uint8_t kRawB[DEVICE_RAW_ID_BYTES] = {0xE6, 0x61, 0x38, 0x54, 0x83, 0x2F, 0x4A, 0x20};

struct Identity {
  char id[DEVICE_ID_LEN + 1];
  uint8_t mac[DEVICE_MAC_BYTES];
  uint8_t subnet[4];
};

Identity identity_of(const uint8_t raw[DEVICE_RAW_ID_BYTES]) {
  device_identity_init(raw);
  Identity out = {};
  std::snprintf(out.id, sizeof(out.id), "%s", device_id());
  device_mac(out.mac);
  device_link_subnet(out.subnet);
  return out;
}

void expect_well_formed(const Identity &identity) {
  TEST_ASSERT_EQUAL_UINT(DEVICE_ID_LEN, std::strlen(identity.id));
  for (const char *c = identity.id; *c != '\0'; ++c) {
    TEST_ASSERT_NOT_NULL_MESSAGE(std::strchr("0123456789ABCDEF", *c), identity.id);
  }
  TEST_ASSERT_EQUAL_HEX8(0x02, identity.mac[0]);      // locally administered, unicast
  TEST_ASSERT_EQUAL_HEX8(0, identity.mac[5] & 0x01);  // the Board's end flips this bit
  TEST_ASSERT_EQUAL_UINT8(172, identity.subnet[0]);
  TEST_ASSERT_TRUE(identity.subnet[1] == 28 || identity.subnet[1] == 29);
  TEST_ASSERT_EQUAL_UINT8(0, identity.subnet[3] % 8);  // the first address of a /29
}

void expect_topics_under(const char *id) {
  char prefix[64];
  std::snprintf(prefix, sizeof(prefix), "/Canary/Devices/%s/", id);
  TEST_ASSERT_EQUAL_STRING(prefix, device_topic(DEVICE_TOPIC_PREFIX));
  for (int i = 0; i < DEVICE_TOPIC_COUNT; ++i) {
    const char *name = device_topic(static_cast<device_topic_t>(i));
    TEST_ASSERT_EQUAL_STRING_LEN(prefix, name, std::strlen(prefix));
  }
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

static void test_before_init_this_is_device_000000(void) {
  TEST_ASSERT_EQUAL_STRING("000000", device_id());
  expect_topics_under("000000");
  uint8_t subnet[4];
  device_link_subnet(subnet);
  TEST_ASSERT_EQUAL_UINT8(172, subnet[0]);
  TEST_ASSERT_EQUAL_UINT8(28, subnet[1]);
}

// BEHAVIOR: MULTI-005
static void test_the_same_unique_id_always_gives_the_same_identity(void) {
  const Identity first = identity_of(kRawA);
  identity_of(kRawB);
  const Identity again = identity_of(kRawA);
  TEST_ASSERT_EQUAL_STRING(first.id, again.id);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(first.mac, again.mac, DEVICE_MAC_BYTES);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(first.subnet, again.subnet, 4);
}

static void test_ids_one_bit_apart_differ_in_every_derived_value(void) {
  const Identity a = identity_of(kRawA);
  const Identity b = identity_of(kRawB);
  expect_well_formed(a);
  expect_well_formed(b);
  TEST_ASSERT_TRUE(std::strcmp(a.id, b.id) != 0);
  TEST_ASSERT_TRUE(std::memcmp(a.mac, b.mac, DEVICE_MAC_BYTES) != 0);
  TEST_ASSERT_TRUE(std::memcmp(a.subnet, b.subnet, 4) != 0);
}

static void test_many_ids_are_well_formed(void) {
  for (unsigned i = 0; i < 2000; ++i) {
    uint8_t raw[DEVICE_RAW_ID_BYTES] = {};
    raw[0] = static_cast<uint8_t>(i);
    raw[7] = static_cast<uint8_t>(i >> 8);
    expect_well_formed(identity_of(raw));
  }
}

static void test_the_topic_names_carry_the_id_and_keep_their_addresses(void) {
  const char *before = device_topic(DEVICE_TOPIC_ACTIVE_PAGE);
  const Identity a = identity_of(kRawA);
  TEST_ASSERT_EQUAL_PTR(before, device_topic(DEVICE_TOPIC_ACTIVE_PAGE));
  expect_topics_under(a.id);
  char expected[64];
  std::snprintf(expected, sizeof(expected), "/Canary/Devices/%s/Status/Pages", a.id);
  TEST_ASSERT_EQUAL_STRING(expected, device_topic(DEVICE_TOPIC_STATUS_PAGES));
}

static void test_the_dhcp_candidate_moves_to_the_boards_subnet(void) {
  const Identity a = identity_of(kRawA);
  network_candidates_set_link_subnet(a.subnet);

  const NetworkCandidate &dhcp = g_network_candidates[kNetworkCandidateCount - 1];
  uint8_t self[4];
  uint8_t peer[4];
  std::memcpy(self, &dhcp.self_ip, sizeof(self));
  std::memcpy(peer, &dhcp.server_ip, sizeof(peer));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(a.subnet, self, 3);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(a.subnet, peer, 3);
  TEST_ASSERT_EQUAL_UINT8(a.subnet[3] + 1, self[3]);
  TEST_ASSERT_EQUAL_UINT8(a.subnet[3] + 2, peer[3]);

  // The Systemcore's own two are fixed, and a /29 holds each pair.
  for (size_t i = 0; i + 1 < kNetworkCandidateCount; ++i) {
    const uint32_t mask = ip4_addr_t NETWORK_LINK_NETMASK.addr;
    TEST_ASSERT_EQUAL_HEX32(g_network_candidates[i].self_ip.addr & mask,
                            g_network_candidates[i].server_ip.addr & mask);
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_before_init_this_is_device_000000);
  RUN_TEST(test_the_same_unique_id_always_gives_the_same_identity);
  RUN_TEST(test_ids_one_bit_apart_differ_in_every_derived_value);
  RUN_TEST(test_many_ids_are_well_formed);
  RUN_TEST(test_the_topic_names_carry_the_id_and_keep_their_addresses);
  RUN_TEST(test_the_dhcp_candidate_moves_to_the_boards_subnet);
  return UNITY_END();
}
