#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "web/dom/document.hpp"
#include "web/dom/node.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/paint/display_list.hpp"

namespace sshos::web::paint {

class ReadingModeBuilder {
 public:
  // DOM + LARGEUR -> LISTE D'AFFICHAGE.
  //
  // ⚠️ PAS DE out.clear() -- §10.2, tâche 7. Un bloc de la liste est PÉRIMÉ
  // ssi son propriétaire a changé, ssi `doc.subtree_modified(owner) >
  // built_at_revision`, ssi `built_at_cols != cols`, ou ssi sa position de
  // tête a changé (`built_at_first`). Piloter la reconstruction par un
  // vidage ferait qu'AUCUNE marque ne serait périmée et que rebuild() ne
  // produirait RIEN -- ÉCRAN BLANC AU PREMIER REDIMENSIONNEMENT, en
  // production. Cas : web_paint_reading_mode_a_width_change_rebuilds_every_block.
  // ET UN DÉFILEMENT (paint() seul, DOM et largeur inchangés) NE REBÂTIT
  // RIEN : tous les blocs restent à jour, la boucle de rebuild() les saute
  // tous. Cas : web_paint_reading_mode_a_second_pass_rebuilds_nothing,
  // web_paint_scrolling_an_html_page_rebuilds_nothing. ⚠️ CETTE DERNIÈRE
  // PROPRIÉTÉ EST STRUCTURELLE, PAS DÉMONTRÉE PAR LA MARQUE : `paint()` est
  // `const` sur `Page`/`HtmlPage`, n'a AUCUN paramètre de largeur, et
  // n'appelle jamais `rebuild()` -- un défilement ne PEUT PAS invoquer ce
  // corps du tout. Ce que `blocks_rebuilt_for_tests()` inchangé prouve
  // vraiment, c'est qu'un SECOND appel EXPLICITE à `rebuild()` (par exemple
  // après un `Stop` levé sans mutation ni redimensionnement, §5.3) ne
  // referait rien -- la garantie « le défilement ne rebâtit rien » vient de
  // ce que `paint()` n'appelle jamais ce chemin, pas d'un raisonnement sur
  // la marque (revue, tour de correction 1).
  //
  // GRAIN DE L'INTERRUPTION : le GLYPHE au rassemblement du texte et la RANGÉE
  // au repli -- exactement les deux grains de wrap_line() (page.cpp), et pour
  // la même raison : ni le bloc seul (un <pre> de 8 Mio est UN bloc) ni le
  // glyphe seul (une page de mille <p> courts) ne borne l'autre forme.
  // ⚠️ SUR in.stopped() ON REND Halt::Stopped EN GARDANT CE QUI EST BÂTI, ET
  // LA REPRISE EST INCRÉMENTALE À DEUX GRAINS -- PAR BLOC *ET*, DEPUIS LE
  // TOUR DE CORRECTION 1, À L'INTÉRIEUR D'UN MÊME BLOC (`en_cours_` ci-
  // dessous) : les blocs déjà estampillés restent à jour, et un bloc encore
  // en cours reprend exactement où il s'est arrêté (le nœud texte, l'octet,
  // la rangée) plutôt que de tout refaire. Sans le second grain, un unique
  // paragraphe ordinaire d'une centaine de mots (donc plus de 256
  // caractères non-espace, kPollInterval, interrupt.hpp) ne convergeait
  // JAMAIS sous une rafale CONTINUE de `Stop` (un pair qui ne ferme jamais
  // le socket, §14.1) : chaque tentative était coupée au même point avant
  // d'avoir fini de RASSEMBLER son propre texte, et rien n'était encore
  // estampillé pour s'en souvenir -- trouvé et prouvé en exécutant, tour de
  // correction 1. Cas :
  // web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped,
  // web_paint_reading_mode_a_continuous_burst_of_stop_still_converges,
  // web_paint_reading_mode_an_ordinary_paragraph_survives_a_continuous_burst.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);

 private:
  // UN GLYPHE DÉCODÉ. Nommé ICI (nested private), et pas dans l'espace de
  // noms anonyme de reading_mode.cpp comme avant le tour de correction 1 :
  // la reprise intra-bloc doit survivre d'un appel de rebuild() au suivant,
  // donc vivre dans un CHAMP de cette classe, donc être un type déclaré ici.
  struct Glyph {
    char32_t ch;
    int width;
    size_t offset;  // décalage OCTET dans le flux décodé
  };

  // L'ÉTAT DE REPRISE DU BLOC PÉRIMÉ EN COURS -- vide entre deux blocs, ou
  // après qu'un bloc est achevé. Ajouté au TOUR DE CORRECTION 1 : sous une
  // rafale CONTINUE de `Stop`, un bloc dont le texte à lui seul dépasse le
  // budget d'un `poll()` (256 opérations) ne finirait JAMAIS s'il repartait
  // de zéro à chaque tentative -- le relecteur l'a démontré avec un `<p>`
  // ordinaire d'environ 80 mots. Ce champ porte donc le rassemblement ET le
  // repli d'UN SEUL bloc à la fois, identifié par `owner` : la marque
  // monotone garantit qu'aucune mutation ne peut avoir touché CE nœud entre
  // deux tentatives sans le re-périmer -- auquel cas cet état est jeté,
  // jamais réutilisé à tort (voir la comparaison `owner` dans rebuild()).
  struct Reprise {
    dom::NodeId owner;

    // PHASE 1, RASSEMBLEMENT : `pile` est la suite du parcours DFS explicite
    // (§C2 de la revue de la tâche 2). `noeud_texte` et `position` reprennent
    // EXACTEMENT où le décodage d'UN nœud Text s'est arrêté -- toujours à
    // une frontière de point de code, puisque l'arrêt survient juste après
    // avoir poussé un glyphe complet (jamais au milieu d'une séquence
    // UTF-8). `noeud_texte` INVALIDE veut dire : entre deux nœuds, rien à
    // reprendre au milieu.
    std::vector<dom::NodeId> pile;
    dom::NodeId noeud_texte;
    size_t position = 0;
    bool espace_en_attente = false;
    std::vector<Glyph> glyphes;         // cumulé sur TOUT le rassemblement
    bool rassemblement_fini = false;    // pile vide ET noeud_texte invalide

    // PHASE 2, REPLI : ne débute qu'une fois rassemblement_fini. `cols` est
    // la largeur SOUS LAQUELLE le repli en cours a été entamé : si elle
    // change entre deux tentatives (redimensionnement pendant une rafale),
    // SEULE cette phase est jetée -- le rassemblement, lui, ne dépend pas
    // de la largeur et reste valide.
    uint16_t cols = 0;
    size_t position_repli = 0;
  };
  std::optional<Reprise> en_cours_;

  [[nodiscard]] Halt build_block(const dom::Document& doc, uint16_t cols, bool premier,
                                 Interrupt& in, Block& b);
  // Rend FAUX ssi interrompu (auquel cas `r` porte l'état exact de reprise).
  [[nodiscard]] bool continuer_rassemblement(const dom::Document& doc, Interrupt& in, Reprise& r);
  [[nodiscard]] bool continuer_noeud_texte(const dom::Document& doc, Interrupt& in, Reprise& r);
  [[nodiscard]] static RowLine make_row(const std::vector<Glyph>& g, size_t debut, size_t fin,
                                        dom::NodeId owner);
};

}  // namespace sshos::web::paint
