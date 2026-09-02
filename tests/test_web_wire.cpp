#include "web/wire/wire.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "common/proto.hpp"
#include "common/overloaded.hpp"
#include "common/wirebuf.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

Grid petite_grille() {
  Grid g;
  g.tab = 3;
  g.seq = 42;
  g.cols = 4;
  g.rows = 2;
  WireRow r0;
  r0.y = 0;
  r0.runs.push_back(WireRun{U'a', Color::rgb(1, 2, 3), Color::indexed(9), attr::Bold, 4});
  WireRow r1;
  r1.y = 1;
  r1.runs.push_back(WireRun{U' ', Color::def(), Color::def(), 0, 4});
  g.rows_data.push_back(r0);
  g.rows_data.push_back(r1);
  return g;
}

// Bat une enveloppe à la main : c'est le seul moyen de fabriquer un corps
// malformé, l'encodeur ne sachant produire que du légal.
std::string enveloppe(uint8_t tag, std::string_view corps) {
  std::string out;
  ByteSink w(out);
  w.u8(tag);
  w.u32(static_cast<uint32_t>(corps.size()));
  out.append(corps);
  return out;
}

// TOUS LES CHAMPS D'UN MESSAGE, EN TEXTE. C'est le correctif du C1 de la
// tranche 4 de la revue finale : le cas d'aller-retour ci-dessous n'assérait
// que `got->index()` -- l'ÉTIQUETTE du variant -- et six champs pouvaient
// disparaître du fil sans qu'un seul des 1 561 cas ne rougisse (`KeyIn::ch`,
// `KeyIn::mods`, `MouseIn::button`, `MouseIn::x`, `MouseIn::y`,
// `MouseIn::mods`). Les coordonnées de la souris, dans un navigateur
// « souris d'abord », étaient transportées par du code qu'aucun test ne
// protégeait.
//
// ⚠️ LA DÉCOMPOSITION STRUCTURÉE EST LE GARDE, PAS LE TEXTE. `const auto&
// [a, b, c] = x` NE COMPILE PLUS le jour où un champ est ajouté ou retiré :
// une comparaison champ à champ écrite à la main, elle, se tairait. Le
// `std::visit` exhaustif ferme l'autre moitié -- une alternative ajoutée au
// variant ne compile pas non plus.
std::string describe(const ToEngine& m) {
  return std::visit(
      overloaded{
          [](const Open& x) {
            const auto& [tab] = x;
            return "Open tab=" + std::to_string(tab);
          },
          [](const Close& x) {
            const auto& [tab] = x;
            return "Close tab=" + std::to_string(tab);
          },
          [](const Navigate& x) {
            const auto& [tab, url] = x;
            return "Navigate tab=" + std::to_string(tab) + " url=" + url;
          },
          [](const Viewport& x) {
            const auto& [tab, cols, rows] = x;
            return "Viewport tab=" + std::to_string(tab) +
                   " cols=" + std::to_string(cols) + " rows=" + std::to_string(rows);
          },
          [](const KeyIn& x) {
            const auto& [tab, in_seq, key, ch, mods] = x;
            return "KeyIn tab=" + std::to_string(tab) +
                   " in_seq=" + std::to_string(in_seq) + " key=" + std::to_string(key) +
                   " ch=" + std::to_string(static_cast<uint32_t>(ch)) +
                   " mods=" + std::to_string(mods);
          },
          [](const MouseIn& x) {
            const auto& [tab, in_seq, action, button, mx, my, mods] = x;
            return "MouseIn tab=" + std::to_string(tab) +
                   " in_seq=" + std::to_string(in_seq) +
                   " action=" + std::to_string(action) +
                   " button=" + std::to_string(button) + " x=" + std::to_string(mx) +
                   " y=" + std::to_string(my) + " mods=" + std::to_string(mods);
          },
          [](const Credit& x) {
            const auto& [tab, seq] = x;
            return "Credit tab=" + std::to_string(tab) + " seq=" + std::to_string(seq);
          },
          [](const Stop& x) {
            const auto& [tab] = x;
            return "Stop tab=" + std::to_string(tab);
          },
          [](const HistoryBack& x) {
            const auto& [tab] = x;
            return "HistoryBack tab=" + std::to_string(tab);
          },
          [](const HistoryForward& x) {
            const auto& [tab] = x;
            return "HistoryForward tab=" + std::to_string(tab);
          },
      },
      m);
}

}  // namespace

TEST(web_wire_roundtrips_every_message_to_the_engine) {
  const std::vector<ToEngine> tous = {
      ToEngine{Open{7}},
      ToEngine{Close{7}},
      ToEngine{Navigate{7, "file:///etc/os-release"}},
      ToEngine{Viewport{7, 100, 36}},
      ToEngine{KeyIn{7, 11, 3, U'z', 4}},
      ToEngine{MouseIn{7, 12, 1, 2, 40, 12, 0}},
      ToEngine{Credit{7, 42}},
      ToEngine{Stop{7}},
      ToEngine{HistoryBack{7}},
      ToEngine{HistoryForward{7}},
  };
  // SI CE CHIFFRE NE CORRESPOND PLUS, c'est qu'une alternative a été ajoutée
  // au variant sans être ajoutée ici : le std::visit de encode() ne compilera
  // pas, mais l'aller-retour, lui, se tairait.
  REQUIRE_EQ(tous.size(), std::variant_size_v<ToEngine>);

  ToEngineDecoder d;
  std::string fil;
  for (const ToEngine& m : tous) fil += encode(m);
  d.feed(fil);

  size_t lus = 0;
  while (const auto got = d.next()) {
    REQUIRE(lus < tous.size());
    // ⚠️ TOUS LES CHAMPS, PAS L'ÉTIQUETTE. `got->index() == tous[lus].index()`
    // -- la seule assertion qu'il y avait ici -- laissait six champs
    // disparaître du fil, la suite ENTIÈRE au vert (revue finale, C1 de la
    // tranche 4). Voir describe() en tête de fichier.
    CHECK_EQ(describe(*got), describe(tous[lus]));
    ++lus;
  }
  CHECK_EQ(lus, tous.size());
  CHECK(!d.failed());
}

TEST(web_wire_roundtrips_a_grid_cell_for_cell) {
  const Grid g = petite_grille();
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  const auto got = d.next();
  REQUIRE(got.has_value());
  const Grid* back = std::get_if<Grid>(&*got);
  REQUIRE(back != nullptr);
  CHECK_EQ(back->tab, g.tab);
  CHECK_EQ(back->seq, g.seq);
  CHECK_EQ(back->cols, g.cols);
  CHECK_EQ(back->rows, g.rows);
  REQUIRE_EQ(back->rows_data.size(), g.rows_data.size());
  CHECK(back->rows_data[0].runs[0].fg == Color::rgb(1, 2, 3));
  CHECK(back->rows_data[0].runs[0].bg == Color::indexed(9));
  CHECK_EQ(back->rows_data[0].runs[0].count, 4);
  CHECK_EQ(static_cast<unsigned>(back->rows_data[0].runs[0].attrs), attr::Bold);
}

TEST(web_wire_fails_on_an_unknown_tag_instead_of_skipping_it) {
  // L'INVERSE EXACT DE proto.cpp, ET C'EST VOULU. Là-bas un tag inconnu est
  // sauté, parce qu'un client et un démon peuvent avoir des âges différents.
  // Ici le moteur est TOUJOURS le même binaire que le démon qui l'a lancé :
  // un tag inconnu veut dire « ce processus n'est pas celui que j'ai lancé ».
  FromEngineDecoder d;
  d.feed(enveloppe(200, "nimporte quoi"));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_viewport_over_the_ceiling) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1);            // tab
  w.u16(kMaxViewportCols + 1);
  w.u16(10);
  ToEngineDecoder d;
  d.feed(enveloppe(4 /* Viewport */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_when_a_grid_announces_more_rows_than_it_declares) {
  // LE CAS QUI PROTÈGE LA MÉMOIRE. Un moteur félon annonce 4 milliards de
  // rangées dans un corps de douze octets : si le décodeur réserve avant de
  // borner, il alloue des gigaoctets DANS LE DÉMON avant de découvrir qu'il
  // n'y a rien à lire.
  std::string corps;
  ByteSink w(corps);
  w.u32(1);          // tab
  w.u32(1);          // seq
  w.u16(10);         // cols
  w.u16(2);          // rows
  w.u32(0xFFFFFFFF); // nombre de rangees annonce
  FromEngineDecoder d;
  d.feed(enveloppe(1 /* Grid */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_when_a_row_carries_more_cells_than_the_grid_is_wide) {
  Grid g = petite_grille();
  g.rows_data[0].runs[0].count = 5;  // la grille fait 4 de large
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_row_index_outside_the_grid) {
  Grid g = petite_grille();
  g.rows_data[1].y = 7;  // la grille fait 2 de haut
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_zero_length_run) {
  Grid g = petite_grille();
  g.rows_data[0].runs[0].count = 0;
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_an_unknown_color_kind) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1); w.u32(1); w.u16(4); w.u16(1);
  w.u32(1);          // une rangee
  w.u16(0);          // y
  w.u32(1);          // une plage
  w.u32(static_cast<uint32_t>(U'x'));
  w.u8(9); w.u8(0); w.u8(0); w.u8(0); w.u8(0);   // ColorKind = 9 : inconnu
  w.u8(0); w.u8(0); w.u8(0); w.u8(0); w.u8(0);
  w.u16(0);          // attrs
  w.u16(1);          // count
  FromEngineDecoder d;
  d.feed(enveloppe(1, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_substitutes_replacement_for_a_surrogate_or_out_of_range_codepoint) {
  // SUBSTITUER, PAS ÉCHOUER, et c'est le §6.3 qui le dit : un point de code
  // illégal est une SALETÉ, pas une violation de protocole -- il ne doit pas
  // coûter l'onglet. Ce qu'il ne doit pas faire, c'est atteindre Cell::ch,
  // où View::put et char_width raisonneraient sur une valeur impossible.
  Grid g = petite_grille();
  g.rows_data[0].runs[0].ch = 0xD800;      // moitie de paire de substitution
  g.rows_data[1].runs[0].ch = 0x110000;    // au-dela du plan 16
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  const auto got = d.next();
  REQUIRE(got.has_value());
  const Grid* back = std::get_if<Grid>(&*got);
  REQUIRE(back != nullptr);
  CHECK(back->rows_data[0].runs[0].ch == U'�');
  CHECK(back->rows_data[1].runs[0].ch == U'�');
  CHECK(!d.failed());
}

TEST(web_wire_fails_on_a_url_over_the_ceiling) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1);
  w.str(std::string(kMaxUrlBytes + 1, 'x'));
  ToEngineDecoder d;
  d.feed(enveloppe(3 /* Navigate */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_trailing_bytes_inside_a_known_message) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1);   // tab
  w.u8(0);    // un octet de trop
  ToEngineDecoder d;
  d.feed(enveloppe(8 /* Stop */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_ceiling_is_four_times_under_the_client_link) {
  // Le pair le MOINS fiable a le plafond le PLUS serré. Si quelqu'un aligne
  // un jour ces deux valeurs « par cohérence », ce cas tombe et dit pourquoi.
  CHECK(web::kMaxMessageBytes * 4 == sshos::kMaxMessageBytes);
}

// LES SIX CAS QUI SUIVENT FERMENT DES SURVIVANTES de la campagne de mutation
// de la tâche 1 (tools/mutation.py, FILES=["src/web/wire/wire.cpp"],
// FILTERS=["web_wire"]) : chacune a un mutant qui tuait tous les cas
// ci-dessus sans en faire échouer un seul.

TEST(web_wire_fails_on_a_grid_over_the_viewport_ceiling) {
  // SURVIVANTE : rien ne testait le plafond cols/rows côté Grid -- seul
  // Viewport (démon -> moteur) l'était.
  std::string corps;
  ByteSink w(corps);
  w.u32(1);                     // tab
  w.u32(1);                     // seq
  w.u16(kMaxViewportCols + 1);  // cols
  w.u16(10);                    // rows
  w.u32(0);                     // aucune rangee
  FromEngineDecoder d;
  d.feed(enveloppe(1 /* Grid */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_an_attribute_bit_outside_the_mask) {
  // SURVIVANTE : aucun cas n'envoyait un bit d'attribut hors de kAttrMask.
  Grid g = petite_grille();
  g.rows_data[0].runs[0].attrs = static_cast<uint16_t>(kAttrMask + 1);
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_trailing_bytes_in_a_status_message) {
  // SURVIVANTE : le seul cas d'octets de trop portait sur ToEngineDecoder
  // (Stop) ; FromEngineDecoder (Status) n'en avait aucun.
  std::string corps;
  ByteSink w(corps);
  w.u32(1);  // tab
  w.u32(2);  // in_seq
  w.str("titre");
  w.str("url");
  w.u8(0);   // un octet de trop
  FromEngineDecoder d;
  d.feed(enveloppe(2 /* Status */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_an_unknown_tag_to_the_engine) {
  // SURVIVANTE : le seul cas de tag inconnu portait sur FromEngineDecoder ;
  // ToEngineDecoder (le lien démon -> moteur) n'en avait aucun. Enveloppe
  // VIDE et c'est délibéré : un corps non vide aurait de toute façon échoué
  // sur « octets de trop », masquant le tag inconnu lui-même.
  ToEngineDecoder d;
  d.feed(enveloppe(200, ""));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_status_title_over_the_ceiling) {
  // SURVIVANTE : rien ne testait le plafond de Status::title.
  std::string corps;
  ByteSink w(corps);
  w.u32(1);  // tab
  w.u32(2);  // in_seq
  w.str(std::string(kMaxTitleBytes + 1, 'x'));
  w.str("url");
  FromEngineDecoder d;
  d.feed(enveloppe(2 /* Status */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_roundtrips_a_status_message) {
  // SURVIVANTE : Status n'avait tout simplement AUCUN cas d'aller-retour --
  // le mutant qui n'écrivait plus in_seq passait inaperçu.
  Status s;
  s.tab = 5;
  s.in_seq = 99;
  s.title = "Exemple";
  s.url = "https://example.test/";
  FromEngineDecoder d;
  d.feed(encode(FromEngine{s}));
  const auto got = d.next();
  REQUIRE(got.has_value());
  const Status* back = std::get_if<Status>(&*got);
  REQUIRE(back != nullptr);
  CHECK_EQ(back->tab, s.tab);
  CHECK_EQ(back->in_seq, s.in_seq);
  CHECK_EQ(back->title, s.title);
  CHECK_EQ(back->url, s.url);
  CHECK(!d.failed());
}

TEST(web_wire_carries_the_two_history_messages_both_ways) {
  // DEUX STRUCTS PLUTÔT QU'UN HistoryGo{int32_t delta} : le delta n'aurait
  // que ±1 comme producteur, et un intervalle inatteignable est la même
  // faute en plus petit.
  for (const ToEngine& m : {ToEngine{HistoryBack{7}}, ToEngine{HistoryForward{7}}}) {
    ToEngineDecoder d;
    d.feed(encode(m));
    const auto vu = d.next();
    REQUIRE(vu.has_value());
    CHECK(!d.failed());
    if (std::holds_alternative<HistoryBack>(m)) {
      REQUIRE(std::holds_alternative<HistoryBack>(*vu));
      CHECK_EQ(std::get<HistoryBack>(*vu).tab, uint32_t(7));
    } else {
      REQUIRE(std::holds_alternative<HistoryForward>(*vu));
      CHECK_EQ(std::get<HistoryForward>(*vu).tab, uint32_t(7));
    }
  }
}

TEST(web_wire_refuses_a_history_frame_with_a_trailing_byte) {
  // MÊME DISCIPLINE QUE LES HUIT AUTRES : un corps qui ne s'épuise pas
  // exactement est un pair qui n'est pas celui qu'on a lancé.
  //
  // ⚠️ L'OCTET DE TROP EST SOUS L'ENVELOPPE, ET IL ÉTAIT AILLEURS. Ce cas
  // écrivait `trame = encode(...); trame += '\0';` -- l'octet tombait donc
  // APRÈS une trame complète et valide, le corps `HistoryBack` s'épuisait
  // EXACTEMENT, et `if (!r.exhausted())` n'était jamais atteint en position
  // fausse. Sa seule assertion était vraie PAR CONSTRUCTION (un octet isolé
  // est plus court qu'un en-tête de trame, donc aucun décodeur, correct ou
  // non, ne peut rendre un second message), et `d.failed()` n'était jamais
  // consulté. Établi par mutation : le contrôle d'exhaustion retiré de
  // `ToEngineDecoder::next()`, cinq cas rougissent et celui-ci reste VERT.
  //
  // Les deux cas frères font l'inverse et portent la propriété
  // (`..._inside_a_known_message`, `..._in_a_status_message`) ; la famille
  // était couverte à huit exemplaires, pas à neuf.
  std::string corps;
  ByteSink w(corps);
  w.u32(1);   // tab
  w.u8(0);    // UN OCTET DE TROP, SOUS L'ENVELOPPE
  ToEngineDecoder d;
  d.feed(enveloppe(9 /* HistoryBack */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}
