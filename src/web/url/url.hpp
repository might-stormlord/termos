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
  // (idem pour parse_url ci-dessous, mais pas pour le même appelant réel :
  // voir la correction ci-dessous) ; balayage.py les signale tous deux
  // comme candidats, le nombre exact se lit à la demande via
  // `python3 tools/balayage.py`, jamais recopié ici -- un compte dans un
  // commentaire pourrit au premier cas de test ajouté, et celui-ci a
  // pourri en un commit. L'APPELANT RÉEL ATTENDU EST LA TÂCHE 10 DU JALON
  // (apps/browser/urlbar), qui normalisera ce qu'affiche la barre
  // d'adresse via serialize(). CE PARAGRAPHE DOIT ÊTRE RETIRÉ dès que ce
  // chemin d'appel existe.
  //
  // RULING T9-R1 (tâche 9, web/loader) : ce paragraphe désignait
  // auparavant « la tâche suivante du jalon (§14.2 : web/url -> web/loader),
  // où Loader::start(Request) analysera l'URL demandée » comme appelant
  // réel -- à la fois pour serialize() ET pour parse_url() ci-dessous.
  // C'était faux pour les deux, et faux de deux façons différentes :
  // `Loader::start(Request)` REÇOIT une Url DÉJÀ analysée (voir
  // web/loader/loader.hpp, struct Request) -- il n'appelle jamais
  // parse_url() lui-même, l'analyse d'une chaîne appartient à l'appelant
  // DE Loader, pas à Loader -- et il ne sérialise rien du tout. Les deux
  // fonctions restent des orphelines déclarées à l'issue de la tâche 9,
  // mais avec des appelants réels DIFFÉRENTS l'un de l'autre : le sien
  // pour serialize() est ci-dessus ; voir parse_url() plus bas pour le
  // sien.
  [[nodiscard]] std::string serialize() const;
};

// nullopt = l'entrée n'est pas une URL valide. [[nodiscard]] : un résultat
// d'analyse ignoré est une erreur de COMPILATION.
//
// ORPHELINE DÉCLARÉE, ET TEMPORAIRE : aucun appelant de production
// aujourd'hui. L'APPELANT RÉEL ATTENDU EST LA TÂCHE 9 BIS DU JALON, où
// `Navigate{chaîne}` analysera l'URL tapée par l'utilisateur -- PAS
// `Loader::start(Request)`, qui reçoit une Url déjà analysée (ruling
// T9-R1, voir le paragraphe orpheline-déclarée de Url::serialize()
// ci-dessus pour le détail de la correction) -- avant de transmettre le
// résultat à `Loader::start(Request{url})`. CE PARAGRAPHE DOIT ÊTRE
// RETIRÉ dès que ce chemin d'appel existe.
[[nodiscard]] std::optional<Url> parse_url(std::string_view input,
                                            const Url* base = nullptr);

}  // namespace sshos::web
