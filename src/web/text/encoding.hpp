#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace sshos::web::text {

// ⚠️ DEUX ÉNUMÉRATEURS DÉSORMAIS, ET C'EST LA TÂCHE 3 QUI POSE LE SECOND :
// `Windows1252` arrive AVEC sa branche de decode() (decoder.cpp), son
// producteur (encoding_from_label ci-dessous) et ses cas -- jamais un
// énumérateur sans producteur, le défaut signature au format énumération qui a
// fait couper `Yield::Suspended` et `HostStatus::NotCallable` (§15.2).
//
// ⚠️ ET `iso-8859-1` N'EST PAS UN TROISIÈME ENCODAGE : la norme Encoding
// mappe `iso-8859-1`, `latin1`, `us-ascii` et `ascii` sur windows-1252 --
// PAS sur un vrai Latin-1. Une page qui déclare l'une des quatre est
// ORDINAIRE, pas un cas tordu, et la traiter en Latin-1 véritable afficherait
// faux sur les guillemets et les tirets typographiques que les vieux fichiers
// contiennent réellement (0x91-0x94 notamment).
enum class Encoding : uint8_t { Utf8, Windows1252 };

// LA TABLE DES ÉTIQUETTES DE LA NORME ENCODING, réduite aux deux seuls
// encodages de ce moteur. `label` est rogné des blancs ASCII et plié en
// minuscules avant comparaison -- « \t UTF-8 \n » et « utf-8 » sont la même
// étiquette. nullopt sur tout le reste (« shift_jis », satellite du J5a).
[[nodiscard]] std::optional<Encoding> encoding_from_label(std::string_view label);

// L'ÉTIQUETTE CANONIQUE, celle qu'on écrit -- jamais un alias repris tel quel
// (`Response::charset` porte toujours "UTF-8" ou "windows-1252", jamais
// "iso-8859-1" même si c'est cette étiquette-là qui a été lue).
[[nodiscard]] std::string_view label_of(Encoding e);

// L'IMAGE DES 32 POSITIONS HAUTES DE windows-1252, 0x80..0x9F. DEUX
// APPELANTS RÉELS, ET C'EST POURQUOI ELLE EST PUBLIQUE : Decoder::decode()
// (decoder.cpp), et l'état NumericCharacterReferenceEnd du tokeniseur (tâche
// 5), dont la norme HTML exige EXACTEMENT ce remplacement pour les
// références numériques de la plage C1 (`&#128;` -> U+20AC). Deux tables
// écrites séparément auraient divergé au premier correctif.
// ⚠️ Hors de 0x80..0x9F elle rend `byte` : la page de code est l'identité
// partout ailleurs (ASCII en bas, Latin-1 en haut), et c'est ce qui rend
// « windows-1252 ne peut jamais échouer » vrai pour les 256 octets.
[[nodiscard]] char32_t windows1252_high(uint8_t byte);

}  // namespace sshos::web::text
