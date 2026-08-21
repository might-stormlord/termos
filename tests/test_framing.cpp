#include "common/framing.hpp"

#include <string>

#include "harness.hpp"
#include "common/wirebuf.hpp"

using namespace sshos;

namespace {

// Des plafonds MINUSCULES, choisis pour que les cas de bord soient
// atteignables sans allouer 32 Mio par cas : c'est tout l'intérêt d'avoir
// sorti les limites dans une structure.
FrameLimits petits() { return FrameLimits{64, 256, 128}; }

std::string frame(uint8_t tag, std::string_view body) {
  std::string out;
  ByteSink w(out);
  w.u8(tag);
  w.u32(static_cast<uint32_t>(body.size()));
  out.append(body);
  return out;
}

}  // namespace

TEST(framing_yields_nothing_until_the_whole_envelope_has_arrived) {
  FrameReader f(petits());
  const std::string wire = frame(7, "bonjour");
  for (size_t i = 0; i + 1 < wire.size(); ++i) {
    f.feed(std::string_view(wire).substr(i, 1));
    CHECK(!f.peek().has_value());
  }
  f.feed(std::string_view(wire).substr(wire.size() - 1, 1));
  const auto got = f.peek();
  REQUIRE(got.has_value());
  CHECK_EQ(static_cast<unsigned>(got->tag), 7u);
  CHECK_EQ(std::string(got->body), std::string("bonjour"));
}

TEST(framing_peek_is_idempotent_until_consume) {
  FrameReader f(petits());
  f.feed(frame(3, "ab"));
  const auto a = f.peek();
  REQUIRE(a.has_value());
  const auto b = f.peek();
  REQUIRE(b.has_value());
  CHECK_EQ(std::string(b->body), std::string("ab"));
  f.consume();
  CHECK(!f.peek().has_value());
}

TEST(framing_fails_on_a_body_over_the_ceiling_without_buffering_it) {
  FrameReader f(petits());
  // Annonce 65 octets pour un plafond de 64, et n'en envoie AUCUN : le refus
  // doit tomber sur l'annonce, pas sur l'arrivée.
  std::string entete;
  ByteSink w(entete);
  w.u8(1);
  w.u32(65);
  f.feed(entete);
  CHECK(!f.peek().has_value());
  CHECK(f.failed());
}

TEST(framing_accepts_a_body_exactly_at_the_ceiling) {
  FrameReader f(petits());
  f.feed(frame(1, std::string(64, 'x')));
  const auto got = f.peek();
  REQUIRE(got.has_value());
  CHECK_EQ(got->body.size(), static_cast<size_t>(64));
  CHECK(!f.failed());
}

TEST(framing_fails_when_the_unconsumed_extent_passes_the_buffer_ceiling) {
  FrameReader f(petits());
  // 256 est le plafond ; on pousse 257 octets sans jamais rien consommer.
  f.feed(std::string(200, 'a'));
  CHECK(!f.failed());
  f.feed(std::string(57, 'b'));
  CHECK(f.failed());
}

TEST(framing_ignores_feed_once_failed) {
  FrameReader f(petits());
  f.fail();
  f.feed(frame(1, "x"));
  CHECK(!f.peek().has_value());
  CHECK(f.failed());
  CHECK(f.buffer_capacity_for_tests() < 64u);
}

TEST(framing_consume_without_peek_does_nothing) {
  FrameReader f(petits());
  f.feed(frame(2, "zz"));
  f.consume();  // aucun peek() préalable
  const auto got = f.peek();
  REQUIRE(got.has_value());
  CHECK_EQ(std::string(got->body), std::string("zz"));
}

TEST(framing_drains_many_small_frames_exactly) {
  // LE CAS QUI MORD LA COMPACTION. Assez de trames pour que buf_.size()
  // dépasse kCompactMinSize (4096) et que pos_ franchisse la moitié : c'est
  // la branche `buf_.erase(0, pos_)`. Sans le `pos_ = 0` qui la suit, le
  // compte tombe.
  FrameReader f(FrameLimits{64, 1024 * 1024, 1024 * 1024});
  std::string wire;
  constexpr int kCount = 2000;
  for (int i = 0; i < kCount; ++i) wire += frame(1, "abcd");
  f.feed(wire);

  int lues = 0;
  while (f.peek().has_value()) {
    ++lues;
    f.consume();
  }
  CHECK_EQ(lues, kCount);
  CHECK(!f.failed());
}

// Trois cas nés d'une campagne de mutation (tâche 0) : chacun tue une
// mutation qui avait survécu aux huit cas ci-dessus.

TEST(framing_releases_capacity_once_fully_drained_past_the_threshold) {
  // MORD : compact() teste `capacity() >= release_capacity` ; une mutation
  // en `>` (frontière stricte) survivait aux huit cas précédents, qui ne
  // vérifient jamais que la capacité a franchi le seuil exact.
  //
  // On ne fige PAS la valeur précise que capacity() atteint après feed() --
  // dépendante de l'implémentation de std::string, exactement ce que ce
  // fichier refuse de figer pour la mutation M6 (voir le commentaire de
  // compact()). Seule la PROPRIÉTÉ compte : la capacité doit avoir atteint
  // au moins le seuil, puis retomber loin en dessous une fois le tampon
  // entièrement drainé.
  constexpr size_t kThreshold = 128;
  FrameReader f(FrameLimits{64, 4096, kThreshold});
  const std::string body(59, 'z');
  const std::string wire = frame(1, body) + frame(1, body);

  f.feed(wire);
  REQUIRE(f.buffer_capacity_for_tests() >= kThreshold);

  for (int i = 0; i < 2; ++i) {
    const auto got = f.peek();
    REQUIRE(got.has_value());
    f.consume();
  }
  CHECK(!f.failed());
  // Entièrement drainé, capacité qui a franchi le seuil : doit libérer sa
  // mémoire plutôt que la garder en réserve.
  CHECK(f.buffer_capacity_for_tests() < kThreshold);
}

TEST(framing_keeps_reallocation_bounded_across_many_small_drains) {
  // MORD : une mutation qui double kCompactMinSize (4096 -> 8192) survivait
  // à framing_drains_many_small_frames_exactly, qui ne vérifie que le
  // COMPTE de trames rendues -- correct quel que soit l'instant où erase()
  // se déclenche (voir son commentaire). Seule la CAPACITÉ physique du
  // tampon trahit un seuil trop haut : nourrir puis vider une trame à la
  // fois force la même suite de réallocations que kCompactMinSize borne.
  //
  // Vérifié séparément (sonde hors-arbre) : sous ce motif exact, la capacité
  // culmine à 7680 avec le seuil réel (4096) contre 15360 si on le double --
  // kBound choisi confortablement entre les deux.
  FrameReader f(FrameLimits{64, 1024 * 1024, 1024 * 1024});
  constexpr size_t kBound = 12000;
  for (int i = 0; i < 6000; ++i) {
    f.feed(frame(1, "abcd"));
    const auto got = f.peek();
    REQUIRE(got.has_value());
    f.consume();
    CHECK(f.buffer_capacity_for_tests() < kBound);
  }
  CHECK(!f.failed());
}

TEST(framing_ignores_a_large_feed_once_failed) {
  // MORD : une mutation qui retire la garde `if (failed_) return;` de
  // feed() survivait à framing_ignores_feed_once_failed, dont la trame
  // ("x", 6 octets) tient entièrement dans le petit-objet optimisé de
  // std::string (capacité ~15 sur libstdc++) : même ajoutée à tort, elle ne
  // fait jamais grossir la capacité au-delà de 64. Un corps de 200 octets
  // force une vraie allocation si la garde est absente.
  FrameReader f(petits());
  f.fail();
  f.feed(frame(1, std::string(200, 'y')));
  CHECK(!f.peek().has_value());
  CHECK(f.failed());
  CHECK(f.buffer_capacity_for_tests() < 64u);
}
