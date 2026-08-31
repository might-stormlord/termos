#include "web/text/decoder.hpp"

#include <string>

#include "harness.hpp"
#include "web/text/encoding.hpp"

using namespace sshos::web::text;

TEST(web_text_decoder_holds_back_a_sequence_cut_at_every_byte) {
  // « é » = C3 A9, « € » = E2 82 AC, « 𝄞 » = F0 9D 84 9E. LE CAS QUI DÉCIDE DE
  // TOUT LE FICHIER : HtmlPage alimente l'analyseur par tranches de 512 octets
  // (§7.6), et une séquence de trois octets tombe à cheval sur une frontière
  // dès la première page accentuée. Un décodeur sans état la rendrait
  // U+FFFD U+FFFD -- silencieusement, et SEULEMENT sur certaines découpes,
  // donc de façon irreproductible.
  const std::string source = "a\xC3\xA9\xE2\x82\xAC\xF0\x9D\x84\x9E z";
  for (size_t coupe = 0; coupe <= source.size(); ++coupe) {
    Decoder d(Encoding::Utf8);
    std::string sortie = d.decode(std::string_view(source).substr(0, coupe));
    sortie += d.decode(std::string_view(source).substr(coupe));
    sortie += d.finish();
    CHECK_EQ(sortie, source);
  }

  // ET OCTET PAR OCTET : la découpe la plus hostile des trois axes d'O1.
  Decoder d(Encoding::Utf8);
  std::string sortie;
  for (char c : source) sortie += d.decode(std::string_view(&c, 1));
  sortie += d.finish();
  CHECK_EQ(sortie, source);
  CHECK(d.encoding() == Encoding::Utf8);
}

TEST(web_text_decoder_replaces_a_malformed_sequence_without_refusing) {
  // UNE PAGE À DEMI LISIBLE BAT UNE PAGE ABSENTE : jamais un refus, jamais une
  // exception, un U+FFFD et on continue.
  Decoder d(Encoding::Utf8);
  const std::string sortie = d.decode(std::string("a\xFFz\xC3(fin"));
  CHECK_EQ(sortie, std::string("a\xEF\xBF\xBDz\xEF\xBF\xBD(fin"));
  CHECK_EQ(d.finish(), std::string(""));
}

TEST(web_text_decoder_finish_flushes_a_truncated_tail) {
  // ⚠️ LE CAS QUI DISCRIMINE LA RETENUE : une queue RETENUE que personne ne
  // vide serait du texte PERDU en silence -- le dernier caractère d'une page
  // tronquée, invisible parce que la page l'est déjà.
  Decoder d(Encoding::Utf8);
  CHECK_EQ(d.decode(std::string("ok\xE2\x82")), std::string("ok"));
  CHECK_EQ(d.finish(), std::string("\xEF\xBF\xBD"));
  CHECK_EQ(d.finish(), std::string(""));   // idempotent : rien ne reste

  // ET LA QUEUE QUI N'EST PAS RETENABLE EST TRAITÉE TOUT DE SUITE : « E2 41 »
  // n'est plus complétable, donc le 'A' ne doit PAS attendre finish(). Une
  // retenue naïve (« il manque des octets, je garde tout ») l'aurait avalé.
  Decoder e(Encoding::Utf8);
  CHECK_EQ(e.decode(std::string("\xE2\x41")), std::string("\xEF\xBF\xBD" "A"));
  CHECK_EQ(e.finish(), std::string(""));
}
