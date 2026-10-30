// src/web/js/chunk.hpp -- LE BYTECODE D'UN SCRIPT : code, constantes,
// gabarits de fonctions, table des lignes. Une cellule du tas (CellKind::Chunk) :
// ses constantes et les noms de ses gabarits sont TRACÉS par le marqueur.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "web/js/ast.hpp"        // FunFlag
#include "web/js/object.hpp"
#include "web/js/regex/regex.hpp"
#include "web/js/value.hpp"

namespace sshos::web::js {

// LE GABARIT D'UNE FONCTION -- ce que `Closure` instancie, et ce que l'entrée
// dans la fonction lit pour la REMONTÉE (hoisting) : ES5.1 §10.5.
struct FunctionTemplate {
  uint32_t entree = 0;                 // décalage du premier opcode du corps
  Str* nom = nullptr;                  // nullptr : anonyme
  std::vector<Str*> parametres;        // internés
  std::vector<Str*> vars;              // déclarations `var` remontées (sans doublon)
  std::vector<uint32_t> fonctions;     // gabarits des déclarations de fonction, remontées
  uint8_t flags = 0;                   // FunFlag (ast.hpp)
  uint32_t ligne = 0;
};

// ⚠️ IMMUABLE APRÈS compile() : les vecteurs ont été CHARGÉS au tas une fois,
// à la fin de la compilation, et `charge_` retient ce montant exact ; c'est
// lui que detruire() décharge. Les faire grossir ensuite ne serait pas compté.
class Chunk final : public Cell {
 public:
  std::vector<uint8_t> code;
  std::vector<Value> constantes;       // nombres et chaînes -- TRACÉES par le marqueur
  std::vector<FunctionTemplate> gabarits;   // [0] = le programme lui-même
  // (décalage, ligne) croissants : la ligne d'un pc pour les messages d'erreur.
  std::vector<std::pair<uint32_t, uint32_t>> lignes;
  // Appelant : Vm::lever(), qui pose `lineNumber` sur l'erreur qu'elle lève
  // (§19.1 : la rangée porte le message ET la ligne).
  [[nodiscard]] uint32_t line_of(uint32_t pc) const;
  // LA TABLE LATÉRALE DU REFUS NOMMÉ (§12.2, décision contestée n° 8) : pour
  // chaque `Call` dont l'appelé est `o.nom`, (pc du Call, indice de `nom` dans
  // constantes), triée par pc. Lue SEULEMENT par la rédaction d'un message.
  std::vector<std::pair<uint32_t, uint32_t>> noms_appeles;
  // Le nom de l'appelé du `Call` au pc donné ; nullptr si l'appel n'est pas
  // nommé. Appelant : Vm::op_appel (le message « … n'est pas une fonction »).
  [[nodiscard]] Str* callee_name_at(uint32_t pc) const;
  // LES PROGRAMMES DES LITTÉRAUX `/…/` (§8 l.855-856, §11.6) : compilés UNE fois avec
  // le script -- une erreur de motif y est une erreur PRÉCOCE (ES5.1 §7.8.5) --,
  // instanciés par `NewRegex k` à CHAQUE évaluation. CHARGÉS au scellement
  // (octets() de chacun, dans charge_), comme les quatre autres vecteurs.
  std::vector<std::unique_ptr<RegexProgram>> motifs;

 private:
  friend class Heap;
  Chunk() : Cell(CellKind::Chunk) {}
  ~Chunk() = default;   // privé : seul Heap détruit
  size_t charge_ = 0;   // ce que les vecteurs ci-dessus imputent au plafond
};

// LE DÉSASSEMBLAGE, POUR LES TESTS : une instruction par ligne,
// « Nom » ou « Nom opérande », les noms et chaînes de la table affichés en
// clair (`GetName x`, `Const "a"`, `Const 2`) ; une cible de saut, un indice
// de gabarit ou un compte en décimal ; `DeclLexical x let` / `DeclLexical x const`.
[[nodiscard]] std::string disassemble_for_tests(const Chunk& c);

}  // namespace sshos::web::js
