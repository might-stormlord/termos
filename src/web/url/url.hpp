#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sshos::web {

// Le modèle du URL Standard (WHATWG) -- analyse, normalisation, résolution
// relative. La portée exacte (et ce qui en est délibérément absent, faute de
// table IDNA complète) est documentée dans tests/test_web_url.cpp et le
// rapport de la tâche 8 (docs/superpowers si conservé, sinon voir l'historique
// git de ce fichier).
struct Url {
  std::string scheme, username, password, host, port, path, query, fragment;

  // has_host DISTINGUE « aucune autorité du tout » (mailto:, data:, un
  // schéma opaque sans "//") de « autorité présente mais hôte vide »
  // (file:///p, ou un schéma générique "a://"). Sans ce champ, host == ""
  // est ambigu entre les deux et serialize() ne peut pas savoir s'il faut
  // écrire "//" -- exactement la raison d'être de has_query/has_fragment
  // pour query/fragment, déjà dans l'interface d'origine. AJOUT par rapport
  // au brief : voir le rapport de tâche 8, section déviations.
  bool has_host = false;
  bool has_query = false;
  bool has_fragment = false;

  // Reconstruit la forme sérialisée (l'« href » du Standard).
  // [[nodiscard]] : une sérialisation ignorée n'a aucune raison d'être
  // calculée.
  //
  // APPELANT DE PRODUCTION (tâche 10) : `WebApp::navigate_to()`
  // (apps/browser/browser.cpp), qui normalise ce qu'affiche la barre
  // d'adresse -- l'ancien paragraphe orpheline-déclarée de cette méthode
  // (tâche 8, corrigé une première fois en RULING T9-R1) est retiré ici,
  // son motif ayant cessé d'être vrai : ce chemin d'appel existe
  // désormais. ⚠️ CE N'EST QU'UN AFFICHAGE, PAS UN FILTRE :
  // `navigate_to()` envoie quand même la chaîne TELLE QUE TAPÉE au moteur
  // (`web::Navigate`), qui refait sa PROPRE analyse avec la vraie URL de
  // base de l'onglet (voir parse_url() ci-dessous) -- une saisie que cette
  // sérialisation locale ne sait pas produire (pas de base disponible côté
  // App) ne doit pas empêcher le moteur de tenter la sienne.
  [[nodiscard]] std::string serialize() const;
};

// nullopt = l'entrée n'est pas une URL valide. [[nodiscard]] : un résultat
// d'analyse ignoré est une erreur de COMPILATION.
//
// APPELANT DE PRODUCTION (tâche 9 bis) : la branche `Navigate` de
// `RendererCore::run()` (web/renderer/renderer.cpp), qui analyse la chaîne
// tapée par l'utilisateur -- avec la précédente URL réussie de l'onglet
// comme base -- avant de transmettre le résultat à
// `Loader::start(Request{url})`, qui reçoit déjà une Url analysée (ruling
// T9-R1). SECOND APPELANT DE PRODUCTION (tâche 10) :
// `WebApp::navigate_to()` (apps/browser/browser.cpp) l'appelle aussi, mais
// SANS base (une App ne garde qu'une chaîne, pas une Url analysée) et
// seulement pour normaliser l'affichage -- voir le commentaire de
// Url::serialize() ci-dessus.
[[nodiscard]] std::optional<Url> parse_url(std::string_view input,
                                            const Url* base = nullptr);

}  // namespace sshos::web
