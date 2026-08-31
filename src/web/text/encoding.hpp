#pragma once

#include <cstdint>

namespace sshos::web::text {

// ⚠️ UN SEUL ÉNUMÉRATEUR À CETTE TÂCHE, ET C'EST LA DOCTRINE DU DÉPÔT, PAS UNE
// AMPUTATION. `Windows1252` arrive à la TÂCHE 3, AVEC sa branche de decode(),
// son producteur (encoding_from_label) et ses cas -- un énumérateur sans
// producteur est le défaut signature au format énumération, celui qui a fait
// couper `Yield::Suspended` et `HostStatus::NotCallable` (§15.2). Le poser
// aujourd'hui, ce serait une branche que -Wswitch obligerait à écrire et que
// rien n'atteindrait.
//
// ⚠️ ET LA TÂCHE 3 NE DOIT PAS LE RÉDUIRE À « UTF-8 SEUL SUFFIT » : la norme
// Encoding mappe `iso-8859-1`, `latin1`, `us-ascii` et `ascii` sur
// windows-1252, et une page qui déclare l'une des quatre est ORDINAIRE.
enum class Encoding : uint8_t { Utf8 };

}  // namespace sshos::web::text
