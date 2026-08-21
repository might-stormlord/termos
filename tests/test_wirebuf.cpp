#include "common/wirebuf.hpp"

#include <string>

#include "harness.hpp"

using namespace sshos;

TEST(wirebuf_writes_big_endian_and_reads_it_back) {
  std::string out;
  ByteSink w(out);
  w.u8(0x7F);
  w.u16(0x1234);
  w.u32(0xDEADBEEF);
  w.str("bonjour");

  // GROS-BOUTISTE, et le test le pine octet par octet : un jour quelqu'un
  // « optimisera » ces fonctions avec un memcpy, et sur x86 le petit-boutisme
  // passerait tous les tests d'aller-retour sans en casser un seul.
  REQUIRE_EQ(out.size(), static_cast<size_t>(1 + 2 + 4 + 4 + 7));
  CHECK_EQ(static_cast<unsigned char>(out[1]), 0x12u);
  CHECK_EQ(static_cast<unsigned char>(out[2]), 0x34u);
  CHECK_EQ(static_cast<unsigned char>(out[3]), 0xDEu);
  CHECK_EQ(static_cast<unsigned char>(out[6]), 0xEFu);

  ByteReader r(out);
  CHECK_EQ(static_cast<unsigned>(r.u8()), 0x7Fu);
  CHECK_EQ(static_cast<unsigned>(r.u16()), 0x1234u);
  CHECK_EQ(r.u32(), 0xDEADBEEFu);
  CHECK_EQ(r.str(), std::string("bonjour"));
  CHECK(r.exhausted());
}

TEST(wirebuf_reader_fails_instead_of_reading_past_the_end) {
  const std::string court = "\x01\x02";
  ByteReader r(court);
  (void)r.u32();
  CHECK(!r.ok());
  CHECK(!r.exhausted());
}

TEST(wirebuf_reader_fails_on_a_string_longer_than_what_remains) {
  // Longueur annoncee : 1000. Octets disponibles : 3.
  std::string wire;
  ByteSink w(wire);
  w.u32(1000);
  wire += "abc";

  ByteReader r(wire);
  CHECK_EQ(r.str(), std::string());
  CHECK(!r.ok());
}

TEST(wirebuf_exhausted_is_false_when_bytes_remain) {
  std::string wire;
  ByteSink w(wire);
  w.u8(1);
  w.u8(2);

  ByteReader r(wire);
  (void)r.u8();
  CHECK(r.ok());
  CHECK(!r.exhausted());  // un octet de queue -- c'est ce que proto.cpp refuse
  (void)r.u8();
  CHECK(r.exhausted());
}
