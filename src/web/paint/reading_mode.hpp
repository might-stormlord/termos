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
  // ⚠️ À CETTE TÂCHE, TOUT EST RECONSTRUIT À CHAQUE APPEL, ET C'EST PROVISOIRE.
  // Le §10.2 INTERDIT le `clear()` dans la version finale : un bloc y est
  // périmé ssi `doc.subtree_modified(owner) > built_at_revision` ou
  // `built_at_cols != cols`. Le piloter par un vidage de liste ferait
  // qu'aucune marque ne serait périmée et que rebuild() ne produirait RIEN --
  // ÉCRAN BLANC AU PREMIER REDIMENSIONNEMENT. Ici il n'y a pas encore de
  // marque (tâche 7), donc pas de piège : reconstruire tout est CORRECT, juste
  // coûteux. ⚠️ LA TÂCHE 7 REMPLACE CE CORPS, elle ne l'ajuste pas, et son cas
  // web_paint_reading_mode_a_width_change_rebuilds_every_block est ce qui
  // l'empêche de retomber dans l'écran blanc.
  //
  // GRAIN DE L'INTERRUPTION : le GLYPHE au rassemblement du texte et la RANGÉE
  // au repli -- exactement les deux grains de wrap_line() (page.cpp), et pour
  // la même raison : ni le bloc seul (un <pre> de 8 Mio est UN bloc) ni le
  // glyphe seul (une page de mille <p> courts) ne borne l'autre forme.
  // ⚠️ SUR in.stopped() ON REND Halt::Stopped EN GARDANT CE QUI EST BÂTI, mais
  // la REPRISE (repartir des blocs encore périmés) attend la tâche 7 : ici la
  // passe suivante recommence. C'est acceptable parce que l'analyse, elle, ne
  // recommence pas -- le document avance à chaque tour, donc un Stop répété ne
  // gèle pas le moteur.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);
};

}  // namespace sshos::web::paint
