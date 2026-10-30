// src/web/js/heap.hpp -- ALLOUER, COMPTER, DÉTRUIRE (tâche 2) et COLLECTER
// (tâche 3) : marquage à pile explicite, tables faibles, points de collecte.
#pragma once
#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>
#include "web/js/chunk.hpp"
#include "web/js/object.hpp"
#include "web/js/string.hpp"

namespace sshos::web::js {

enum class NativeId : uint16_t;   // native.hpp : le tas n'a besoin que du rang

class Tracer {
 public:
  void trace(Cell* c);            // no-op sur nullptr ; empile si non marquée
  void trace(const Value& v) { trace(v.as_cell()); }
 private:
  friend class Heap;
  // ⚠️ PILE EXPLICITE, JAMAIS LA RÉCURSION. Deux SIGSEGV par récursion au J2 ;
  // un graphe JS profond de 100 000 se fabrique en une ligne.
  // gris_ grossit SANS passer par charge() : vecteur TEMPORAIRE de la collecte,
  // borné par le nombre de cellules vivantes (8 octets chacune), donc sous le
  // plafond. Le charger ferait échouer une collecte faute de plafond : pire.
  std::vector<Cell*> gris_;
};

// LES RACINES QUI VIENNENT D'AILLEURS QUE DU TAS. Phase 1.
class RootSource {
 public:
  virtual ~RootSource() = default;
  virtual void trace_roots(Tracer& t) = 0;
};

// LES TABLES FAIBLES. Phase 2 : APRÈS le marquage, AVANT le balayage -- l'ordre
// n'est pas commutatif (avant : elle libérerait des vivants ; après : elle
// lirait des cellules déjà libérées).
class WeakHolder {
 public:
  virtual ~WeakHolder() = default;
  virtual void drop_unmarked() = 0;
};

[[nodiscard]] bool is_marked(const Cell* c);

// ⚠️ ORPHELINE DÉCLARÉE (add/remove_weak_holder) : leur appelant de
// production est le pont (phase C : la table d'enveloppeurs) ; retirer cette
// mention à son arrivée. Les *_for_tests n'en auront jamais. Tout le reste a
// le sien : new_string, intern, new_chunk, charge, decharge
// (Compiler::compile(), Obj), new_object, new_array, new_env, new_function,
// new_intrinsic, new_native (le constructeur de la Vm), new_arguments, new_box,
// new_regex, new_regex_literal (regexp_instancier),
// pressure, Execution,
// add/remove_root_source (la machine, tâche 7), collect_when_idle
// (Vm::collecter_au_repos(), pour Vm::eval() : avant de compiler, puis pour
// recompiler ou rejouer la remontée après un refus ; WindowHeap s'y ajoutera
// en phase C, §10.4 bis).
class Heap {
 public:
  // ⚠️ NON MESURÉES (§16.1). kHardBytes est le PLAFOND ; au-delà, les
  // fabriques rendent nullptr et l'appelant DOIT le propager.
  static constexpr size_t kSoftBytes = 32u * 1024u * 1024u;
  static constexpr size_t kHardBytes = 64u * 1024u * 1024u;

  explicit Heap(size_t dur = kHardBytes);
  ~Heap();                       // détruit TOUT, type exact
  Heap(const Heap&) = delete;
  Heap& operator=(const Heap&) = delete;

  [[nodiscard]] Str* new_string(std::u16string_view s);   // CONTENU, jamais interné
  [[nodiscard]] Str* intern(std::u16string_view s);       // NOMS (littéraux du bytecode)
  [[nodiscard]] PlainObj* new_object(Obj* prototype);
  [[nodiscard]] Arr* new_array(Obj* prototype);
  // `objet` : pour Declarative, nullptr => le tas crée un PlainObj À PROTOTYPE NUL.
  [[nodiscard]] Env* new_env(EnvKind k, Obj* objet, Env* parent);
  // LA PREMIÈRE des quatre fabriques de Fun du §10 de la spec ; new_native
  // (11b), new_bound (11d) ; new_foreign_method arrive avec son producteur
  // (phase C). `portee` est un Env* (précision du 6 septembre au §5.4), pas un Obj*.
  [[nodiscard]] Fun* new_function(Obj* prototype, Chunk* c, uint32_t gabarit, Env* portee,
                                  Value this_lexical);
  // UNE INTRINSÈQUE RECONNUE PAR LE RÉPARTITEUR (§12.1) : `eval` (tâche 8).
  [[nodiscard]] Fun* new_intrinsic(Obj* prototype, IntrinsicId id);
  // UN NATIF (§9.5) : la ligne `id` de kNatives. ⚠️ Diverge de la spec
  // (`new_native(const NativeEntry*, Obj*)`) : un NativeId se range dans un
  // uint16_t et ne pend jamais.
  [[nodiscard]] Fun* new_native(Obj* prototype, NativeId id);
  // UNE FONCTION LIÉE (§6.2, §10). `argv` est recopié (chargé). nullptr au plafond.
  // PRÉCONDITION : `cible` n'est pas une Bound (`bind` aplatit, object.hpp).
  // ⚠️ Diverge de la spec (§10 : `new_bound(Fun*, Value, const Value*, size_t)`) :
  // le prototype en premier, comme toutes les fabriques livrées.
  [[nodiscard]] Fun* new_bound(Obj* prototype, Fun* cible, Value this_lie, const Value* argv, size_t argc);
  // L'OBJET `arguments` LIÉ (§20.2) : `mapped[i]` est le nom du paramètre que
  // l'indice i lie dans `env`, ou nullptr. Le vecteur est CHARGÉ à sa
  // capacité, et déchargé par detruire().
  [[nodiscard]] Args* new_arguments(Obj* prototype, Env* env, const std::vector<Str*>& mapped);
  // UNE BOX (§6.2). ⚠️ Le prototype est un PARAMÈTRE, et la signature diverge de
  // la spec (§10 : `new_box(Value prim, BoxClass k)`) : le tas ne connaît pas
  // les intrinsèques -- ils appartiennent à la Vm, comme pour new_object().
  [[nodiscard]] Box* new_box(Obj* prototype, Value primitive, BoxClass k);
  // UNE RegExp DE `new RegExp` (§11.6) : le programme est POSSÉDÉ, et chargé à
  // octets() AVEC la cellule. nullptr au plafond (le programme est alors libéré
  // par le unique_ptr : rien n'est retenu).
  [[nodiscard]] Regex* new_regex(Obj* prototype, std::unique_ptr<RegexProgram> programme);
  // UNE RegExp D'UN LITTÉRAL : le programme `indice` de porteur->motifs, EMPRUNTÉ.
  // La cellule trace `porteur` : le Chunk -- et donc son programme et sa charge --
  // vit au moins autant qu'elle. nullptr au plafond.
  [[nodiscard]] Regex* new_regex_literal(Obj* prototype, Chunk* porteur, uint32_t indice);
  // LE BYTECODE, CONSTRUIT HORS DU TAS PUIS SCELLÉ ICI : les six vecteurs
  // sont CHARGÉS à leur capacité (gabarits compris : leurs vecteurs propres ;
  // motifs compris : octets() de chaque programme), comme ceux d'un Obj.
  // nullptr au plafond -- rien n'est alors retenu.
  // `noms_appeles` : la table latérale du refus nommé (chunk.hpp, 12a).
  // `motifs` : les programmes des littéraux `/…/` (chunk.hpp, satellite R4a).
  [[nodiscard]] Chunk* new_chunk(std::vector<uint8_t> code, std::vector<Value> constantes,
                                 std::vector<FunctionTemplate> gabarits,
                                 std::vector<std::pair<uint32_t, uint32_t>> lignes,
                                 std::vector<std::pair<uint32_t, uint32_t>> noms_appeles = {},
                                 std::vector<std::unique_ptr<RegexProgram>> motifs = {});

  // ⚠️ LA COMPTABILITÉ N'EST PAS SEULEMENT CELLE DES CELLULES : les vecteurs
  // derrière Obj (props_, index_) et Arr (dense_) vivent HORS des cellules et
  // échapperaient au plafond -- puis RLIMIT_AS tuerait LE MOTEUR. Tout ce qui
  // grossit charge ici, et décharge en rétrécissant ou à la destruction.
  [[nodiscard]] bool charge(size_t octets);
  void decharge(size_t octets);
  // Compte d'office ce qui est DÉJÀ tenu (excédent de capacité d'un vecteur) :
  // jamais sous-compté. live_ peut alors dépasser hard_, d'au plus le surplus
  // d'UN reserve ; dans cet état charge() et allouer() CONTINUENT de refuser
  // (ils testent live_ >= hard_ avant toute soustraction non signée).
  void charge_forced(size_t octets) { live_ += octets; }

  // VRAI dès que le SEUIL COURANT est franchi, ou qu'une allocation a été
  // refusée depuis la dernière collecte. Lu par la boucle de la machine
  // (tâche 7) et par Vm::eval() avant de compiler, JAMAIS par une fabrique :
  // une fabrique ne collecte jamais.
  //
  // ⚠️ LE SEUIL SE RÉARME APRÈS CHAQUE COLLECTE (revue finale de la phase A,
  // C1). Un seuil FIXE à kSoftBytes collectait à CHAQUE instruction dès que
  // les VIVANTS dépassaient kSoftBytes (120 010 collectes pour une boucle de
  // 10 000 tours). Voir rearmer() dans heap.cpp pour la politique.
  [[nodiscard]] bool pressure() const { return stress_ || refus_ || live_ >= seuil_; }

  void add_root_source(RootSource* s);
  void remove_root_source(RootSource* s);   // ⚠️ un pont détruit qui oublie ceci
  void add_weak_holder(WeakHolder* w);      //    est tracé à la collecte suivante
  void remove_weak_holder(WeakHolder* w);

  // LE SECOND POINT DE COLLECTE, HORS EXÉCUTION (§10.4 bis de la spec). Il
  // REFUSE -- rend faux, ne collecte pas -- si une exécution est en cours sur
  // ce tas : la propriété « jamais de collecte pendant qu'un natif tient un
  // Cell* nu » est alors VÉRIFIÉE À L'EXÉCUTION, pas seulement par discipline.
  [[nodiscard]] bool collect_when_idle();

  // LE MARQUEUR D'EXÉCUTION. La Vm (tâche 7) en tient un pendant dispatch().
  class Execution {
   public:
    explicit Execution(Heap& h) : h_(h) { ++h_.en_execution_; }
    ~Execution() { --h_.en_execution_; }
    Execution(const Execution&) = delete;
    Execution& operator=(const Execution&) = delete;
   private:
    Heap& h_;
  };

  // ⚠️ FRÈRE EXACT DE InputStream::set_compact_at_for_tests() : sans elle,
  // aucune fixture n'atteint le plafond (spec §10).
  // Pose aussi seuil_ = soft, et EFFACE refus_.
  void set_limits_for_tests(size_t doux, size_t dur);
  [[nodiscard]] size_t collections_for_tests() const { return collections_; }
  // ⚠️ MODE TORTURE (§10.3) -- NON FACULTATIF : pressure() rend VRAI À CHAQUE
  // appel, donc la machine collecte à CHAQUE frontière d'instruction.
  void set_gc_stress_for_tests(bool on) { stress_ = on; }

  [[nodiscard]] size_t live_bytes_for_tests() const { return live_; }
  [[nodiscard]] size_t cells_for_tests() const { return cells_; }
  // LE NOMBRE DE NOMS, PAS la taille de la table (qui compte aussi les cases
  // vides et les tombes).
  [[nodiscard]] size_t interned_for_tests() const { return interned_count_; }

  // L'ÉPOQUE DES ÉCRITURES SUR OBJETS PRÉEXISTANTS (Debug ; vide en Release).
  // CE QU'ELLE COMPTE, exactement : (1) chaque mutateur d'Obj/Arr/Args
  // (object.cpp : push_property et donc add_own/add_accessor/reinserer,
  // remove_own, put_index, set_length, remove_index, despecialiser,
  // prevent_extensions, make_length_readonly, set_own_attributes, unmap) ;
  // (2) chaque écriture de CHAMP que la machine fait elle-même dans vm.cpp --
  // `value`, `flags`, `getter`, `setter` d'une Property, et la case dense du
  // chemin direct d'op_elem -- chacune précédée d'un note_write du PORTEUR de
  // la propriété (`grep -n "note_write" src/web/js/vm.cpp`). Elle ne compte PAS
  // la pile, les trames, les gestionnaires, exception_ ni l'environnement : les
  // autres asserts de Retry de dispatch() les tiennent.
  // Statique parce que plusieurs mutateurs n'ont pas de Heap& (remove_own,
  // prevent_extensions, unmap). La machine marque le début de chaque
  // instruction ; l'assert de Retry de dispatch() exige que l'époque n'ait pas
  // bougé (§9.2 : « aucun effet visible »), et celui d'appeler_natif l'exige
  // d'un natif qui rend Interrupted.
  // ⚠️ STATIQUES (décision contestée n° 5) : les rangs sont communs à tous les
  // tas, croissants -- une instruction ne voit qu'un tas, la comparaison tient.
  static void note_write(const Cell* c) {
#ifndef NDEBUG
    if (c->serie_ < serie_debut_) ++epoque_;
#else
    (void)c;
#endif
  }
  static void mark_instruction_start() {
#ifndef NDEBUG
    serie_debut_ = serie_courante_;
#endif
  }
  [[nodiscard]] static uint64_t write_epoch() {
#ifndef NDEBUG
    return epoque_;
#else
    return 0;
#endif
  }

 private:
#ifndef NDEBUG
  static inline uint64_t serie_courante_ = 0;   // incrémentée par enfiler()
  static inline uint64_t serie_debut_ = 0;
  static inline uint64_t epoque_ = 0;
#endif
  friend class Vm;          // déclarée à la tâche 7 ; seule appelante de
  void collect_garbage();   // collect_garbage() DANS l'exécution
  void tracer_enfants(Tracer& t, Cell* c);   // switch EXHAUSTIF, jumeau de detruire()
  void purger_interned();   // phase 2 : les noms non marqués quittent la table
  std::vector<RootSource*> racines_;
  std::vector<WeakHolder*> faibles_;
  uint32_t en_execution_ = 0;
  size_t collections_ = 0;
  bool stress_ = false;

  void rearmer();                        // pose seuil_ d'après les vivants (après collecte)
  void* allouer(size_t octets);          // nullptr au plafond
  void enfiler(Cell* c, size_t octets);  // pose bytes_/next_, compte
  void detruire(Cell* c);                // switch EXHAUSTIF sur cell_kind()

  Cell* toutes_ = nullptr;
  size_t live_ = 0, soft_ = kSoftBytes, hard_;
  // LE SEUIL COURANT DE pressure() : soft_ tant qu'aucune collecte n'a eu
  // lieu, puis réarmé par chaque collecte (rearmer()).
  size_t seuil_ = kSoftBytes;
  // Une allocation (ou une charge) a été REFUSÉE depuis la dernière collecte :
  // le tas est plein de ce qu'aucune collecte n'a encore trié. Sans ce
  // drapeau, un Abort(Heap) sous le seuil courant laissait un tas plein que
  // rien ne vidait avant la compilation suivante (revue finale, I2).
  bool refus_ = false;
  size_t cells_ = 0;
  // LA TABLE D'INTERNEMENT. Faible à partir de la tâche 3 (purgée au balayage).
  std::vector<Str*> interned_;          // hachage ouvert sur Str::hash()
  size_t interned_count_ = 0;
};

}  // namespace sshos::web::js
