#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sshos::web {

// Le modele du URL Standard (WHATWG) -- analyse, normalisation, resolution
// relative. La portee exacte (et ce qui en est delibrement absent, faute de
// table IDNA complete) est documentee dans tests/test_web_url.cpp et le
// rapport de la tache 8 (docs/superpowers si conserve, sinon voir l'historique
// git de ce fichier).
struct Url {
  std::string scheme, username, password, host, port, path, query, fragment;

  // has_host DISTINGUE « aucune autorite du tout » (mailto:, data:, un
  // schema opaque sans "//") de « autorite presente mais hote vide »
  // (file:///p, ou un schema generique "a://"). Sans ce champ, host == ""
  // est ambigu entre les deux et serialize() ne peut pas savoir s'il faut
  // ecrire "//" -- exactement la raison d'etre de has_query/has_fragment
  // pour query/fragment, deja dans l'interface d'origine. AJOUT par rapport
  // au brief : voir le rapport de tache 8, section deviations.
  bool has_host = false;
  bool has_query = false;
  bool has_fragment = false;

  // Reconstruit la forme serialisee (l'« href » du Standard).
  // [[nodiscard]] : une serialisation ignoree n'a aucune raison d'etre
  // calculee.
  //
  // ORPHELINE DECLAREE, ET TEMPORAIRE (tache 8) : aucun appelant de
  // production aujourd'hui -- seul tests/test_web_url.cpp l'appelle (15
  // fois pour parse_url, 8 pour serialize() ; balayage.py les signale tous
  // deux comme candidats, src=0/tests=15 et src=0/tests=8). L'appelant reel
  // attendu est la tache suivante du jalon (§14.2 : web/url -> web/loader),
  // ou `Loader::start(Request)` analysera l'URL demandee et
  // `apps/browser/urlbar` normalisera ce qu'affiche la barre d'adresse via
  // serialize(). CE PARAGRAPHE DOIT ETRE RETIRE des que ce chemin d'appel
  // existe.
  [[nodiscard]] std::string serialize() const;
};

// nullopt = l'entree n'est pas une URL valide. [[nodiscard]] : un resultat
// d'analyse ignore est une erreur de COMPILATION.
//
// Voir le paragraphe orpheline-declaree de Url::serialize() ci-dessus :
// meme situation, meme appelant reel attendu.
[[nodiscard]] std::optional<Url> parse_url(std::string_view input,
                                            const Url* base = nullptr);

}  // namespace sshos::web
