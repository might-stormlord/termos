#include "web/engine/make_page.hpp"

#include <string>

#include "web/engine/html_page.hpp"

namespace sshos::web {
namespace {

// Le type de média NU : sans paramètres, sans blancs de bord, en minuscules
// ASCII. Écrit ici plutôt que réutilisé depuis web/loader : `ci_equals()` y
// vit dans un espace de noms ANONYME (loader.cpp:32), donc inatteignable, et
// l'exposer serait élargir la surface publique du chargeur pour un appelant.
std::string type_nu(std::string_view mime) {
  size_t fin = mime.find(';');
  if (fin == std::string_view::npos) fin = mime.size();
  size_t debut = 0;
  while (debut < fin && (mime[debut] == ' ' || mime[debut] == '\t')) ++debut;
  while (fin > debut && (mime[fin - 1] == ' ' || mime[fin - 1] == '\t')) --fin;
  std::string out(mime.substr(debut, fin - debut));
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  }
  return out;
}

}  // namespace

std::unique_ptr<Page> make_page(const Response& resp, const Url& base) {
  if (!resp.ok) return std::make_unique<PlainTextPage>("Erreur : " + resp.error);
  if (type_nu(resp.mime) == "text/html") {
    // ⚠️ LA TÂCHE 3 AJOUTE ICI `resp.charset` : HtmlPage(resp.body,
    // resp.charset, base). Une ligne, et elle EST la preuve de l'appelant du
    // décodeur multi-encodages.
    return std::make_unique<HtmlPage>(resp.body, base);
  }
  return std::make_unique<PlainTextPage>(resp.body);
}

}  // namespace sshos::web
