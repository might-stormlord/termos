// src/web/engine/halt.hpp -- POSÉ À CÔTÉ D'interrupt.hpp, ET POUR LA MÊME
// RAISON : Interrupt dit « arrête-toi », Halt dit « je me suis arrêté ». Les
// deux moitiés du même contrat, et il n'en existait qu'une au J1.
//
// ⚠️ CET EN-TÊTE EST UNE FEUILLE : il n'inclut RIEN de web/. C'est ce qui
// permet à web/dom, web/html et web/paint de le nommer sans traîner
// web/wire derrière eux (règle R-C1, §4.2), et tools/couches.py le vérifie.
#pragma once
#include <cstdint>

namespace sshos::web {

// ⚠️ CE TYPE EXISTE PARCE QUE `Page::layout()` RENDAIT `void`. RendererCore
// posait `st.needs_layout = false` INCONDITIONNELLEMENT après l'appel
// (web/renderer/renderer.cpp:442) : une mise en page interrompue par un
// « Stop » était traitée comme TERMINÉE, et le document restait à moitié
// replié pour toujours, sans qu'aucun chemin ne puisse le finir. Ce n'est
// pas un oubli d'écriture, c'est une valeur de retour absente.
//
// DEUX VALEURS, PAS TROIS. Un tri-état {Clean, Needed, Abandoned} a été écrit
// puis retiré : `Abandoned` et `Clean` auraient eu exactement la même règle de
// sortie, donc aucun consommateur ne les aurait distingués -- un énumérateur
// sans producteur observable, la faute même que ce jalon existe pour fermer.
enum class Halt : uint8_t {
  Done,     // allé jusqu'au bout : le résultat est COMPLET
  Stopped,  // Interrupt::stopped() est devenu vrai : le résultat est PARTIEL
};

}  // namespace sshos::web
