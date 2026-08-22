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
  // ORPHELINE DÉCLARÉE, ET TEMPORAIRE (tâche 8) : aucun appelant de
  // production aujourd'hui -- ses appelants sont des tests, uniquement
  // (idem pour parse_url ci-dessous) ; balayage.py les signale tous deux
  // comme candidats, le nombre exact se lit à la demande via
  // `python3 tools/balayage.py`, jamais recopié ici -- un compte dans un
  // commentaire pourrit au premier cas de test ajouté, et celui-ci a
  // pourri en un commit. L'appelant réel attendu est la tâche suivante du
  // jalon (§14.2 : web/url -> web/loader), où `Loader::start(Request)`
  // analysera l'URL demandée et `apps/browser/urlbar` normalisera ce
  // qu'affiche la barre d'adresse via serialize(). CE PARAGRAPHE DOIT ÊTRE
  // RETIRÉ dès que ce chemin d'appel existe.
  [[nodiscard]] std::string serialize() const;
};

// nullopt = l'entrée n'est pas une URL valide. [[nodiscard]] : un résultat
// d'analyse ignoré est une erreur de COMPILATION.
//
// Voir le paragraphe orpheline-déclarée de Url::serialize() ci-dessus :
// même situation, même appelant réel attendu.
[[nodiscard]] std::optional<Url> parse_url(std::string_view input,
                                            const Url* base = nullptr);

}  // namespace sshos::web
