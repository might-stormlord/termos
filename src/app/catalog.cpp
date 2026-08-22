#include "app/catalog.hpp"

#include "apps/browser/browser.hpp"
#include "apps/browser/spawn.hpp"
#include "apps/editor/editor.hpp"
#include "apps/files/files.hpp"
#include "apps/terminal.hpp"
#include "daemon/daemonize.hpp"              // pour daemon_exe_path(), et pour lui seul

namespace sshos {
namespace {

std::unique_ptr<App> make_terminal() { return std::make_unique<Terminal>(); }
std::unique_ptr<App> make_files() { return std::make_unique<Files>(); }
std::unique_ptr<App> make_editor() { return std::make_unique<Editor>(); }

// PAR CHEMIN, PAS PAR INODE : après une mise à jour, l'inode de ce processus
// est l'ancienne version. C'est la même raison qui a sorti ce geste de
// main.cpp pour le client (voir daemon_exe_path).
std::unique_ptr<App> make_browser() {
  const std::string exe = daemon_exe_path();
  return std::make_unique<WebApp>([exe] { return spawn_engine(exe); });
}

}  // namespace

// Ce fichier inclut les en-têtes de `apps/`, donc `app/` dépend ici de
// `apps/`. C'est la seule entorse à la règle de dépendance du projet, et
// elle est délibérée : le catalogue est par définition la liste de ce qui
// existe. (Il a longtemps nommé `apps/bloc.hpp`, disparu au commit
// `f119b26` quand les applications de démonstration sont devenues des
// doublures de test.)
// Le contrat lui-même (app/app.hpp) reste totalement ignorant de ses
// implémentations.
const std::vector<CatalogEntry>& catalog() {
  static const std::vector<CatalogEntry> entries = {
      // Le Terminal EN TETE : c'est desormais la raison d'etre du bureau.
      {"terminal", "Terminal", &make_terminal},
      {"fichiers", "Fichiers", &make_files},
      {"editeur", "Editeur", &make_editor},
      {"navigateur", "Navigateur", &make_browser},
  };
  return entries;
}

const CatalogEntry* catalog_find(std::string_view id) {
  for (const auto& e : catalog()) {
    if (e.id == id) return &e;
  }
  return nullptr;
}

}  // namespace sshos
