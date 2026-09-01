// src/web/dom/write_outcome.hpp -- EN-TÊTE FEUILLE, il n'inclut que <cstdint>.
// TROIS ISSUES, PAS UN `bool`. document.write hors analyse implique un
// document.open() -- jeter le document et repartir -- et un booléen ne peut
// pas l'exprimer. Le type de RETOUR est justement ce qu'on ne peut pas changer
// après coup sans toucher chaque liaison écrite d'ici là ; il coûte zéro
// aujourd'hui.
//
// ⚠️ IL VIT DANS web/dom ET NON DANS web/html, ET C'EST LA RÈGLE DE COUCHES QUI
// LE DÉCIDE : DomHost::WriteHook le nommera dans sa signature (tâche 10), et
// web/dom -> web/html est une arête INTERDITE (couches.py). L'inverse --
// web/html -> web/dom -- est autorisée et déjà empruntée par TreeBuilder, donc
// input_stream.hpp et parser.hpp l'incluent sans rien coûter. La conception
// écrivait `std::function<html::WriteOutcome(...)>` sous un commentaire
// affirmant que le std::function existait « exactement parce que web/dom n'a
// pas le droit de connaître web/html » : nommer html::WriteOutcome EST
// connaître web/html, et couches.py l'aurait rejeté à la première exécution.
#pragma once
#include <cstdint>

namespace sshos::web::dom {

// ⚠️ CHECK_EQ NE COMPILE PAS SUR CE TYPE (décision transverse n° 1 du plan) :
// le show<T> générique du harnais fait `os << v` et un enum class n'a pas
// d'operator<<. Les cas écrivent CHECK(a == b).
enum class WriteOutcome : uint8_t {
  Written,           // inséré au point d'insertion
  NoInsertionPoint,  // hors analyse -> document.open() implicite (J3)
  Quota,             // kMaxWrittenBytes franchi -> ignoré
};

}  // namespace sshos::web::dom
