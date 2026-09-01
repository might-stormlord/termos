#pragma once

#include <cstdint>

#include "web/dom/document.hpp"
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
  // web_paint_scrolling_an_html_page_rebuilds_nothing.
  //
  // GRAIN DE L'INTERRUPTION : le GLYPHE au rassemblement du texte et la RANGÉE
  // au repli -- exactement les deux grains de wrap_line() (page.cpp), et pour
  // la même raison : ni le bloc seul (un <pre> de 8 Mio est UN bloc) ni le
  // glyphe seul (une page de mille <p> courts) ne borne l'autre forme.
  // ⚠️ SUR in.stopped() ON REND Halt::Stopped EN GARDANT CE QUI EST BÂTI, ET
  // LA REPRISE EST INCRÉMENTALE : les blocs déjà estampillés dans cette passe
  // ou une passe antérieure restent à jour et ne sont PAS refaits -- c'est ce
  // qui fait qu'une rafale de `Stop` continue (un pair qui ne ferme jamais le
  // socket, §14.1) ne fait plus PIÉTINER le document indéfiniment : chaque
  // tour interrompu conserve le travail déjà fait, au pire un seul bloc
  // partiel est repris, jamais toute la liste. Cas :
  // web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);
};

}  // namespace sshos::web::paint
