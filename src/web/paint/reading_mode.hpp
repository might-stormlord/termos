#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "render/cell.hpp"
#include "web/dom/document.hpp"
#include "web/dom/node.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/paint/display_list.hpp"

namespace sshos::web::paint {

// LE CONTEXTE HÉRITÉ D'UN BLOC -- §10.3. Recalculé À CHAQUE TENTATIVE (jamais
// stocké entre deux reprises) : il ne dépend que de (doc, owner, premier), et
// aucun des trois ne peut changer entre un Halt::Stopped et la reprise
// suivante -- une mutation aurait déjà rendu le bloc périmé plus haut dans
// rebuild(), et un redimensionnement n'affecte que le repli, pas ce
// contexte. Le recalculer est donc TOUJOURS sûr, et bien meilleur marché
// qu'un second état à invalider.
struct BlockContext {
  uint16_t indent = 0;        // colonnes de retrait
  std::string prefix;         // « │ » par blockquote englobant, UTF-8
  std::string marker;         // « • » ou « N. » -- seulement sur un <li>
  bool pre = false;
  bool leading_blank = false; // la règle de l'interligne, quatre clauses
  uint16_t attrs = 0;         // Bold pour h1..h6
  bool rule_under = false;    // h1 et h2 seulement
  bool fill_rule = false;     // <hr> : la rangée EST le filet
  bool is_list_container = false;  // <ul>/<ol> eux-mêmes
  // ⚠️ TOUR DE CORRECTION 1. Un <ul>/<ol> SANS AUCUN <li> ne doit PAS
  // réclamer la quatrième clause de l'interligne : sans ce champ, une liste
  // vide ouvre sa propre rangée vide (clause 4, "propriétaire <ul>/<ol>")
  // PUIS le bloc suivant, la croyant être du contenu réel, ouvre LA SIENNE
  // -- deux rangées vides au lieu d'une, en milieu de document comme en fin.
  bool list_has_items = false;
};

class ReadingModeBuilder {
 public:
  // DOM + LARGEUR -> LISTE D'AFFICHAGE.
  //
  // ⚠️ PAS DE out.clear() -- §10.2, tâche 7. Un bloc de la liste est PÉRIMÉ
  // ssi son propriétaire a changé, ssi `doc.subtree_modified(owner) >
  // built_at_revision`, ssi `built_at_cols != cols`, ou ssi sa position de
  // tête a changé (`built_at_first`). Cas :
  // web_paint_reading_mode_a_width_change_rebuilds_every_block,
  // web_paint_reading_mode_a_second_pass_rebuilds_nothing,
  // web_paint_scrolling_an_html_page_rebuilds_nothing.
  //
  // GRAIN DE L'INTERRUPTION : le GLYPHE au rassemblement, la RANGÉE au
  // repli -- exactement les deux grains de wrap_line() (page.cpp).
  // ⚠️ SUR in.stopped() ON REND Halt::Stopped EN GARDANT CE QUI EST BÂTI, ET
  // LA REPRISE EST INCRÉMENTALE À DEUX GRAINS -- PAR BLOC *ET*, À L'INTÉRIEUR
  // D'UN MÊME BLOC (`en_cours_` ci-dessous). Hérité de la tâche 7 (tour de
  // correction 1) et ÉTENDU ici : le mode lecture complet ajoute des PHASES
  // (rassemblement stylé, repli pre/prose/liste/citation) mais ne retire RIEN
  // à la reprise -- une phase non reprenable rouvrirait le Critical que la
  // tâche 7 a fermé. Cas :
  // web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped,
  // web_paint_reading_mode_a_continuous_burst_of_stop_still_converges,
  // web_paint_reading_mode_an_ordinary_paragraph_survives_a_continuous_burst.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);

 private:
  // UN GLYPHE DÉCODÉ, ÉTENDU (tâche 8) au style hérité, au nœud d'origine et
  // au SAUT DE RANGÉE FORCÉ (`<br>`, ou `\n` d'un `<pre>`). Un glyphe
  // `hard_break` ne se peint jamais : c'est un marqueur pour le repli, pas
  // du contenu -- `ch`/`width`/`offset` n'y sont pas significatifs.
  struct Glyph {
    char32_t ch = 0;
    int width = 0;
    size_t offset = 0;          // décalage OCTET dans le flux décodé
    sshos::Style style;
    dom::NodeId node;
    bool hard_break = false;
  };

  // L'ÉTAT DE REPRISE DU BLOC PÉRIMÉ EN COURS -- vide entre deux blocs.
  // Hérité de la tâche 7, ÉTENDU pour porter le style hérité le long de la
  // pile explicite (`PileItem`) et l'état propre au mode `<pre>` (`col_pre`,
  // la colonne courante pour la tabulation, remise à zéro à chaque saut).
  struct Reprise {
    dom::NodeId owner;

    // PHASE 1, RASSEMBLEMENT : pile explicite (jamais la pile d'appel,
    // §C2 tâche 2) portant, PAR ENTRÉE, le style hérité de la descente --
    // c'est ce qu'un appel récursif ferait porter par la pile d'appel
    // elle-même ; ici il doit vivre dans la donnée, pour survivre à une
    // interruption.
    struct PileItem {
      dom::NodeId id;
      sshos::Style style;
    };
    std::vector<PileItem> pile;
    bool amorce = false;        // la pile a-t-elle déjà été semée ?
    dom::NodeId noeud_texte;
    sshos::Style style_texte;
    size_t position = 0;
    bool espace_en_attente = false;
    size_t col_pre = 0;         // colonne courante en <pre>, pour la tabulation
    std::vector<Glyph> glyphes;
    bool rassemblement_fini = false;

    // PHASE 2, REPLI.
    uint16_t cols = 0;
    size_t position_repli = 0;
  };
  std::optional<Reprise> en_cours_;

  [[nodiscard]] static std::vector<dom::NodeId> block_owners(const dom::Document& doc);
  [[nodiscard]] static BlockContext context_of(const dom::Document& doc, dom::NodeId owner,
                                               bool premier);

  // ⚠️ TOUR DE CORRECTION 1. VRAI ssi `n` a au moins un enfant DIRECT
  // d'ÉLÉMENT de bloc -- c'est ce qui distingue un conteneur MIXTE (du texte
  // nu ou de l'inline directement à côté d'un bloc, ex. `<body>hello<p>
  // world</p>bye</body>`) d'un conteneur PUR (tout son contenu direct est en
  // ligne, ex. n'importe quel `<p>texte</p>` ordinaire). Un conteneur mixte
  // se scinde en COURSES (block_owners()) et ne rassemble RIEN lui-même
  // (build_block()) : sans cette distinction, `<body>` rassemblerait « hello »
  // et « bye » lui-même, EN PLUS des propriétaires de course qui les
  // couvrent déjà -- doublé, et dans le mauvais ordre (« hellobye » avant
  // « world »).
  [[nodiscard]] static bool a_un_enfant_de_bloc(const dom::Document& doc, dom::NodeId n);

  // `dernier` et `contenu_avant` portent la rangée de FIN de document
  // (justifiée empiriquement, voir Block::built_at_last) : le dernier
  // propriétaire de la liste, s'il a lui-même du contenu ou si un bloc
  // antérieur en a déjà produit, gagne une rangée vide de queue.
  [[nodiscard]] Halt build_block(const dom::Document& doc, uint16_t cols, bool premier,
                                 bool dernier, bool contenu_avant, Interrupt& in, Block& out);

  // Rendent FAUX ssi interrompu (auquel cas `r` porte l'état exact de reprise).
  [[nodiscard]] bool continuer_rassemblement(const dom::Document& doc, const BlockContext& ctx,
                                             Interrupt& in, Reprise& r) const;
  [[nodiscard]] bool continuer_noeud_texte(const dom::Document& doc, const BlockContext& ctx,
                                           Interrupt& in, Reprise& r) const;
  // Rend FAUX ssi interrompu. `pre` distingue le repli BRUTAL, verbatim, sans
  // absorption d'espace (<pre>) du repli GREEDY sur frontière de mots avec
  // espaces réduits (tout le reste).
  [[nodiscard]] static bool continuer_repli(const BlockContext& ctx, uint16_t cols, bool pre,
                                            Interrupt& in, Reprise& r, Block& out);

  // COMPOSENT UNE RANGÉE : indentation, préfixe, marqueur (première rangée
  // seulement, en creux ailleurs -- le retrait suspendu), puis le contenu
  // [debut, fin) de `glyphes`. Statiques : ils ne lisent que leurs arguments.
  [[nodiscard]] static RowLine make_row(const BlockContext& ctx, bool premiere,
                                        const std::vector<Glyph>& glyphes, size_t debut,
                                        size_t fin);
  static void push_deco(RowLine& row, char32_t cp);
  static void push_deco_str(RowLine& row, const std::string& s);
  static void push_glyph(RowLine& row, const Glyph& g);
};

}  // namespace sshos::web::paint
