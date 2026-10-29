// LA CASSE (tâche 10b de la phase B, §11.7, D.2 m21).
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::en_utf8;

namespace {
std::string maj(std::u16string_view s) {
  Interrupt in; std::u16string o;
  if (vers_majuscules(s, in, o, Str::kMaxLength) != Casse::Ok) return "ECHEC";
  return en_utf8(o);
}
std::string min(std::u16string_view s) {
  Interrupt in; std::u16string o;
  if (vers_minuscules(s, in, o, Str::kMaxLength) != Casse::Ok) return "ECHEC";
  return en_utf8(o);
}
}  // namespace

TEST(web_js_case_maps_beyond_ascii) {
  CHECK_EQ(maj(u"été"), std::string("ÉTÉ"));
  CHECK_EQ(min(u"ÉTÉ"), std::string("été"));
  CHECK_EQ(maj(u"abc-XYZ"), std::string("ABC-XYZ"));
  CHECK_EQ(min(u"Ǆǅ"), std::string("ǆǆ"));   // Ǆ ǅ -> ǆ ǆ
  CHECK_EQ(maj(u"ǅ"), std::string("Ǆ"));
  CHECK_EQ(maj(u"āă"), std::string("ĀĂ"));   // une plage À PAS 2
  // L'AUTRE moitié de l'alternance n'a pas de mapping dans ce sens : sans le pas,
  // Ā (U+0100) deviendrait ÿ (U+00FF), la source juste avant la plage.
  CHECK_EQ(maj(u"ĀĂ"), std::string("ĀĂ"));
  CHECK_EQ(min(u"āă"), std::string("āă"));
}

TEST(web_js_case_applies_the_unconditional_expansions) {
  CHECK_EQ(maj(u"ß"), std::string("SS"));
  CHECK_EQ(maj(u"straße"), std::string("STRASSE"));
  CHECK_EQ(maj(u"ﬀ"), std::string("FF"));                  // ﬀ
  CHECK_EQ(maj(u"ŉ"), std::string("ʼN"));             // ŉ -> ʼN
  CHECK_EQ(min(u"İ"), std::string("i̇"));             // İ -> i̇ (DEUX unités)
}

TEST(web_js_case_does_not_apply_conditional_mappings) {
  // ÉCART DÉLIBÉRÉ n° 3 (§20.1) : pas de sigma final.
  CHECK_EQ(min(u"ΑΣ"), std::string("ασ"));   // ΑΣ -> ασ, pas ας
  CHECK_EQ(min(u"I"), std::string("i"));                         // pas de règle turque
}

TEST(web_js_case_leaves_surrogates_alone_as_es51_says) {
  CHECK_EQ(maj(u"\U00010428"), std::string("\U00010428"));       // ES5.1 §15.5.4.16
  Interrupt in; std::u16string o;
  REQUIRE(vers_majuscules(std::u16string(1, char16_t(0xD800)), in, o, 10) == Casse::Ok);
  CHECK(o.size() == 1 && o[0] == 0xD800);                         // isolé : recopié
}

TEST(web_js_case_canonicalize_has_its_two_clauses) {
  CHECK(canonicaliser(u'k') == u'K');
  CHECK(canonicaliser(u'é') == u'É');
  CHECK(canonicaliser(u'ſ') == u'ſ');   // ſ : majuscule S < 128, ch >= 128
  CHECK(canonicaliser(u'ı') == u'ı');   // ı : idem
  CHECK(canonicaliser(u'K') == u'K');   // K (Kelvin) : déjà majuscule
  CHECK(canonicaliser(u'ß') == u'ß');   // ß : majuscule de DEUX unités
  CHECK(canonicaliser(u'1') == u'1');
  // Majuscule de DEUX unités dont la première est >= 128 : seule la clause
  // « longueur != 1 » les retient (ß, dont la première unité est S, passe par l'autre).
  CHECK(canonicaliser(u'ŉ') == u'ŉ');   // ŉ -> ʼN
  CHECK(canonicaliser(u'ΐ') == u'ΐ');   // ΐ -> Ϊ́ (3 unités)
}

TEST(web_js_case_is_bounded_and_interruptible) {
  Interrupt in; std::u16string o;
  CHECK(vers_majuscules(u"ßßß", in, o, 5) == Casse::TropLongue);   // 6 > 5
  CHECK(vers_majuscules(u"ßß", in, o, 4) == Casse::Ok);
  const std::u16string grand(1u << 20, u'a');
  int appels = 0;
  Interrupt stop([&] { return ++appels == 2; });
  CHECK(vers_minuscules(grand, stop, o, Str::kMaxLength) == Casse::Interrompu);
  CHECK(appels >= 2);
}

// Équivalence sur les 65 536 unités avec la FORME D'ORIGINE (qui construisait une
// Interrupt et une chaîne), gardée ici comme oracle.
TEST(web_js_case_canonicalize_without_allocation_equals_the_original_form) {
  auto ancienne = [](char16_t ch) -> char16_t {
    Interrupt in; std::u16string m;
    if (vers_majuscules(std::u16string_view(&ch, 1), in, m, 3) != Casse::Ok) return ch;
    if (m.size() != 1) return ch;
    const char16_t cu = m[0];
    if (ch >= 128 && cu < 128) return ch;
    return cu;
  };
  int ecarts = 0;
  for (uint32_t c = 0; c <= 0xFFFF; ++c)
    if (canonicaliser(static_cast<char16_t>(c)) != ancienne(static_cast<char16_t>(c))) ++ecarts;
  CHECK_EQ(ecarts, 0);
}
