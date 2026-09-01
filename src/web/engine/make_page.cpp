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
    // ⚠️ `resp.charset` AVAIT UN ÉCRIVAIN DEPUIS LE J1 (le champ existait,
    // loader.hpp:31) ET AUCUN LECTEUR NULLE PART DANS LE DÉPÔT. Cette tâche
    // lui donne les deux : le Loader l'écrit (load_file()/load_data_url()),
    // et cette ligne le lit. Sans elle, `decide()`, `encoding_from_label()`,
    // `label_of()`, `windows1252_high()` et la branche windows-1252 du
    // décodeur n'auraient pour tout appelant que des cas -- exactement ce que
    // tools/atteignabilite.py existe pour signaler.
    return std::make_unique<HtmlPage>(resp.body, resp.charset, base);
  }
  return std::make_unique<PlainTextPage>(resp.body);
}

}  // namespace sshos::web
