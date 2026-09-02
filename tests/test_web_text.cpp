#include "web/text/decoder.hpp"

#include <string>

#include "harness.hpp"
#include "web/text/encoding.hpp"
#include "web/text/sniff.hpp"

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

TEST(web_text_the_four_legacy_labels_are_windows_1252) {
  // LA RAISON D'ÊTRE DU SECOND ENCODAGE (décision 3) : la norme Encoding
  // mappe ces quatre-là sur windows-1252, et une page qui déclare l'une des
  // quatre est une page ORDINAIRE, pas un cas tordu.
  for (const char* l : {"iso-8859-1", "latin1", "us-ascii", "ascii"}) {
    const auto e = encoding_from_label(l);
    REQUIRE(e.has_value());
    CHECK(*e == Encoding::Windows1252);
  }
  CHECK_EQ(std::string(label_of(Encoding::Windows1252)), std::string("windows-1252"));
  CHECK_EQ(std::string(label_of(Encoding::Utf8)), std::string("UTF-8"));
}

TEST(web_text_a_label_is_trimmed_and_case_folded) {
  const auto e = encoding_from_label("  \t UTF-8 \n ");
  REQUIRE(e.has_value());
  CHECK(*e == Encoding::Utf8);
  CHECK(!encoding_from_label("shift_jis").has_value());   // satellite J5a
  CHECK(!encoding_from_label("").has_value());
}

TEST(web_text_windows1252_maps_its_thirty_two_high_positions) {
  CHECK_EQ(windows1252_high(0x80), U'€');   // €
  CHECK_EQ(windows1252_high(0x92), U'’');   // apostrophe typographique
  CHECK_EQ(windows1252_high(0x9F), U'Ÿ');   // Ÿ
  // LES CINQ POSITIONS « NON ASSIGNÉES » DE LA PAGE DE CODE PORTENT, DANS
  // L'INDEX DE LA NORME ENCODING, LES CONTRÔLES C1 HOMONYMES. Un U+FFFD ici
  // serait une invention, et c'est ce qui donne son sens à « windows-1252 ne
  // peut pas échouer ».
  for (const uint8_t b : {0x81, 0x8D, 0x8F, 0x90, 0x9D}) {
    CHECK_EQ(windows1252_high(b), static_cast<char32_t>(b));
  }
}

TEST(web_text_windows1252_never_produces_a_replacement) {
  std::string tous;
  for (int b = 0; b < 256; ++b) tous += static_cast<char>(b);
  Decoder d(Encoding::Windows1252);
  const std::string out = d.decode(tous);
  CHECK(out.find("\xEF\xBF\xBD") == std::string::npos);
  CHECK(d.finish().empty());
}

TEST(web_text_windows1252_reads_an_accented_page) {
  Decoder d(Encoding::Windows1252);
  // « Éditée » en windows-1252 : C9 64 69 74 E9 65
  CHECK_EQ(d.decode("\xC9\x64\x69\x74\xE9\x65"), std::string("Éditée"));
}

TEST(web_text_the_decoder_keeps_a_sequence_cut_by_a_slice) {
  // LA RAISON D'ÊTRE DE LA REPRISE : kFeedSlice coupe au milieu d'une séquence
  // dès la première page accentuée, et un décodeur sans état rendrait deux
  // U+FFFD -- silencieusement, et seulement sur certaines découpes.
  // ⚠️ CONCATÉNATION ADJACENTE OBLIGATOIRE : "a\xE2\x82\xACb" ne compile PAS
  // -- l'échappement \x est GLOUTON et avale tous les chiffres hexadécimaux
  // qui suivent, y compris le 'b' de fin (un chiffre hexadécimal valide),
  // produisant \xACb = 0xACB, hors de portée d'un char. Erreur trouvée dans
  // le brief de la tâche, jamais compilée telle quelle.
  const std::string src = "a\xE2\x82\xAC" "b";   // a € b
  for (size_t coupe = 1; coupe < src.size(); ++coupe) {
    Decoder d(Encoding::Utf8);
    std::string out = d.decode(std::string_view(src).substr(0, coupe));
    out += d.decode(std::string_view(src).substr(coupe));
    out += d.finish();
    CHECK_EQ(out, std::string("a€b"));
  }
}

TEST(web_text_finish_flushes_a_truncated_sequence_as_one_replacement) {
  Decoder d(Encoding::Utf8);
  CHECK_EQ(d.decode("ab\xE2\x82"), std::string("ab"));
  CHECK_EQ(d.finish(), std::string("\xEF\xBF\xBD"));
  CHECK_EQ(d.finish(), std::string(""));   // vider deux fois ne rend rien de plus
}

TEST(web_text_a_leading_bom_is_stripped_once_and_only_once) {
  Decoder d(Encoding::Utf8);
  // Le BOM en tête part ; un U+FEFF plus loin dans le document RESTE : la
  // norme n'en retire qu'un, en tête, et le second est un caractère ordinaire.
  CHECK_EQ(d.decode("\xEF\xBB\xBFsalut\xEF\xBB\xBF"), std::string("salut\xEF\xBB\xBF"));
}

TEST(web_text_a_bom_split_across_two_slices_is_still_stripped) {
  Decoder d(Encoding::Utf8);
  std::string out = d.decode("\xEF\xBB");
  out += d.decode("\xBFsalut");
  out += d.finish();
  CHECK_EQ(out, std::string("salut"));
}

TEST(web_text_bom_beats_a_contrary_transport_label) {
  // ORDRE DE LA NORME, ET LE BOM GAGNE TOUJOURS -- même contre un transport
  // qui dit le contraire, même contre un <meta> contraire.
  CHECK(decide("\xEF\xBB\xBF<html>", "windows-1252") == Encoding::Utf8);
  const auto b = bom("\xEF\xBB\xBF");
  REQUIRE(b.has_value());
  CHECK(*b == Encoding::Utf8);
  // ⚠️ FF FE ET FE FF NE SONT PAS DES ENCODAGES DE CE MOTEUR : les deux UTF-16
  // appartiennent au satellite du J5a. Rendre nullopt (et non « UTF-8 ») est
  // une DÉCLARATION, pas un oubli -- la page sera lue en UTF-8 et sera
  // illisible, ce qui est visible, alors qu'un repli silencieux ne l'est pas.
  CHECK(!bom("\xFF\xFE<").has_value());
  CHECK(!bom("\xFE\xFF<").has_value());
}

TEST(web_text_the_transport_label_beats_a_meta) {
  const std::string doc = "<meta charset=\"utf-8\"><p>x</p>";
  CHECK(decide(doc, "iso-8859-1") == Encoding::Windows1252);
}

TEST(web_text_decide_reads_a_meta_charset_inside_the_prescan) {
  CHECK(decide("<html><head><meta charset=windows-1252>", "") == Encoding::Windows1252);
  CHECK(decide("<meta http-equiv='Content-Type' "
               "content='text/html; charset=iso-8859-1'>", "") ==
        Encoding::Windows1252);
  // Un http-equiv qui n'est PAS content-type ne décide rien.
  CHECK(decide("<meta http-equiv='refresh' content='0; charset=iso-8859-1'>", "") ==
        Encoding::Utf8);
}

// L'ÉTAPE 1 DU « prescan a byte stream to determine its encoding » CONSOMME
// LES COMMENTAIRES. Sans elle, un `<meta charset>` laissé EN COMMENTAIRE
// au-dessus du vrai est lu comme s'il était vivant, et une page française
// sort en mojibake sur CHAQUE accent -- un motif que les pages écrites à la
// main produisent réellement.
TEST(web_text_decide_does_not_read_a_meta_charset_inside_a_comment) {
  CHECK(decide("<!-- <meta charset=windows-1252> -->", "") == Encoding::Utf8);
  // LE CAS RÉEL : l'ancien <meta> commenté au-dessus du vrai.
  CHECK(decide("<!-- <meta charset=\"windows-1252\"> -->\n<meta charset=\"utf-8\">", "") ==
        Encoding::Utf8);
  // ET LE SYMÉTRIQUE : le vrai <meta> APRÈS un commentaire est toujours lu.
  CHECK(decide("<!-- rien ici -->\n<meta charset=\"windows-1252\">", "") ==
        Encoding::Windows1252);
  // UN COMMENTAIRE NON CLOS N'AVALE PAS LE DOCUMENT EN BOUCLE.
  CHECK(decide("<!-- <meta charset=windows-1252>", "") == Encoding::Utf8);
}

TEST(web_text_decide_stops_at_the_prescan_boundary) {
  // LA BORNE DU PRÉ-BALAYAGE EST CE QUI REND LE REDÉMARRAGE ATTEIGNABLE : un
  // <meta> au-delà de kSniffBytes n'est PAS vu ici, et c'est HtmlPage qui le
  // rattrapera. Sans cette borne, le redémarrage n'aurait aucun producteur.
  std::string doc(kSniffBytes, ' ');
  doc += "<meta charset=windows-1252>";
  CHECK(decide(doc, "") == Encoding::Utf8);
  std::string juste_avant(kSniffBytes - 28, ' ');
  juste_avant += "<meta charset=windows-1252>";
  CHECK(decide(juste_avant, "") == Encoding::Windows1252);
}

TEST(web_text_decide_defaults_to_utf8_and_that_is_a_declared_deviation) {
  // LA NORME fait dépendre le défaut de la LOCALE (fr -> windows-1252). Ce
  // moteur choisit UTF-8 : un .html local sans déclaration, écrit en 2026, est
  // UTF-8 bien plus souvent, et lire de l'UTF-8 comme du windows-1252 produit
  // du mojibake sur CHAQUE caractère accentué -- dans un projet dont tous les
  // commentaires sont en français accentué, ce mode d'échec se verrait tous
  // les jours. Déviation figée ici pour ne pas être redécouverte comme un
  // défaut de conformité.
  CHECK(decide("<p>rien du tout</p>", "") == Encoding::Utf8);
  CHECK(decide("", "") == Encoding::Utf8);
  CHECK(decide("<p>x</p>", "invente-1234") == Encoding::Utf8);
}
