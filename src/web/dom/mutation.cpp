#include "web/dom/mutation.hpp"

#include <string>

namespace sshos::web::dom {

NodeId Mutation::alloc(NodeKind k, SourceSpan span) {
  if (doc_.live_ >= Document::kMaxNodes) return kNullNode;

  uint32_t index = 0;
  if (!doc_.free_.empty()) {
    index = doc_.free_.back();
    doc_.free_.pop_back();
  } else {
    index = static_cast<uint32_t>(doc_.slots_.size());
    doc_.slots_.push_back(Document::Slot{});
  }

  Document::Slot& s = doc_.slots_[index];
  // ⚠️ LA GÉNÉRATION NE REPART PAS DE ZÉRO SUR UN CRÉNEAU RECYCLÉ : destroy()
  // l'a déjà incrémentée. Ici on remet seulement le reste à neuf, et on saute
  // zéro si le compteur a rebouclé -- une gen nulle rendrait valid() faux sur
  // un nœud VIVANT, c'est-à-dire un nœud invisible à tout le moteur.
  if (s.gen == 0) s.gen = 1;
  s.kind = k;
  s.alive = true;
  s.parent = s.first = s.last = s.prev = s.next = kNullNode;
  s.name.clear();
  s.data.clear();
  s.attrs.clear();
  s.span = span;
  ++doc_.live_;
  return NodeId{index, s.gen};
}

NodeId Mutation::create_element(std::string_view local_name, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Element, span);
  if (Document::Slot* s = doc_.at(n)) s->name.assign(local_name);
  if (!n.valid()) return kNullNode;                 // kMaxNodes atteint
  touch(n, ++doc_.revision_);
  return n;
}

NodeId Mutation::create_text(std::string_view data, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Text, span);
  if (Document::Slot* s = doc_.at(n)) s->data.assign(data);
  if (!n.valid()) return kNullNode;                 // kMaxNodes atteint
  touch(n, ++doc_.revision_);
  return n;
}

NodeId Mutation::create_comment(std::string_view data, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Comment, span);
  if (Document::Slot* s = doc_.at(n)) s->data.assign(data);
  if (!n.valid()) return kNullNode;                 // kMaxNodes atteint
  touch(n, ++doc_.revision_);
  return n;
}

NodeId Mutation::create_doctype(std::string_view name, std::string_view public_id,
                                std::string_view system_id, bool force_quirks,
                                SourceSpan span) {
  const NodeId n = alloc(NodeKind::DocumentType, span);
  Document::Slot* s = doc_.at(n);
  if (s == nullptr) return n;
  s->name.assign(name);
  // LE DOCTYPE EST UNIQUE DANS UN DOCUMENT : le premier posé gagne, comme la
  // table d'identifiants. Les identifiants exotiques et le drapeau vivent SUR
  // LE DOCUMENT et non dans le créneau : deux std::string et un bool par nœud
  // pour un nœud par document seraient du gâchis, pour rien, au plafond
  // kMaxNodes.
  if (!doc_.alive(doc_.doctype_)) {
    doc_.doctype_ = n;
    doc_.doctype_public_.assign(public_id);
    doc_.doctype_system_.assign(system_id);
    doc_.doctype_force_quirks_ = force_quirks;
  }
  touch(n, ++doc_.revision_);
  return n;
}

// LE SEUL ÉCRIVAIN DE LA MARQUE, et il n'y a qu'un point. §9. Voir
// mutation.hpp pour pourquoi `rev` est un PARAMÈTRE et non
// `++doc_.revision_` posé ici.
void Mutation::touch(NodeId n, uint64_t rev) {
  if (!doc_.alive(n)) return;
  for (NodeId a = n; a.valid(); a = doc_.slots_[a.index].parent) {
    Document::Slot& s = doc_.slots_[a.index];
    if (s.subtree >= rev) break;          // L'ARRÊT ANTICIPÉ
    s.subtree = rev;
    ++doc_.propagation_steps_;
  }
}

bool Mutation::is_ancestor_or_self(NodeId maybe_ancestor, NodeId n) const {
  for (NodeId a = n; a.valid(); a = doc_.slots_[a.index].parent) {
    if (a == maybe_ancestor) return true;
  }
  return false;
}

void Mutation::detach(NodeId child) {
  Document::Slot* c = doc_.at(child);
  if (c == nullptr || !c->parent.valid()) return;
  Document::Slot* p = doc_.at(c->parent);
  if (p == nullptr) {
    c->parent = kNullNode;
    return;
  }
  if (c->prev.valid()) {
    doc_.slots_[c->prev.index].next = c->next;
  } else {
    p->first = c->next;
  }
  if (c->next.valid()) {
    doc_.slots_[c->next.index].prev = c->prev;
  } else {
    p->last = c->prev;
  }
  c->prev = c->next = c->parent = kNullNode;
}

bool Mutation::insert_before(NodeId parent, NodeId child, NodeId before) {
  if (!doc_.alive(parent) || !doc_.alive(child)) return false;
  const NodeKind pk = doc_.slots_[parent.index].kind;
  if (pk != NodeKind::Document && pk != NodeKind::Element) return false;
  // ⚠️ ET LA BORNE SYMÉTRIQUE, SUR L'ENFANT -- LA QUATRIÈME DE LA FAMILLE DES
  // PRÉCONDITIONS, ET ELLE MANQUAIT. Ce verbe validait le genre du PARENT et
  // JAMAIS celui de l'ENFANT. Vérifié en exécutant, par la surface même que
  // JavaScript atteindra au J3 : `document.createElement('div')` puis
  // `div.appendChild(document)` rendait `HostStatus::Ok`, et le nœud
  // `Document` acquérait un parent -- `doc.parent(doc.root())` cessait de
  // rendre `nullopt`. `DomHost::appendChild` ne rattrape pas (il contrôle le
  // genre de `self`, l'arité, le type du variant et `alive(c)`, jamais le
  // GENRE de `c`), et le garde de cycle non plus : `is_ancestor_or_self(root,
  // div)` remonte depuis `div`, détaché, donc ne trouve rien.
  //
  // ⚠️ CE QUE ÇA NE CASSAIT PAS, et il faut le dire : aucun cycle ne se
  // formait (20 graines x 4 000 opérations de fuzz, `root` délibérément
  // offert comme enfant, l'invariant parent<->liste tenait partout). Ce que
  // ça cassait, c'est que l'arène quittait les règles de forme du DOM SANS LE
  // DIRE, avec une cascade déjà visible : `set_property(div, "textContent")`
  // tombait sur `destroy()` qui refuse la racine, la boucle s'arrêtait sur son
  // `break` défensif -- et le `Document` restait enfant du `div`, avec le
  // texte ajouté APRÈS lui.
  //
  // C'est `HierarchyRequestError` dans les deux cas de la norme DOM : un
  // `Document` n'est enfant de personne, un `DocumentType` n'est enfant que du
  // `Document`.
  const NodeKind ck = doc_.slots_[child.index].kind;
  if (ck == NodeKind::Document) return false;
  if (ck == NodeKind::DocumentType && pk != NodeKind::Document) return false;
  // LE CYCLE : `child` ancêtre de `parent`, ou `parent` lui-même.
  // ⚠️ DÉVIATION DU CORPS DE LA TÂCHE 2 (constat C3 de la revue), ET ELLE EST
  // MESURÉE : le corps écrivait `if (is_ancestor_or_self(child, parent))` tout
  // court, ce qui REMONTE JUSQU'À LA RACINE À CHAQUE INSERTION. Or le
  // constructeur d'arbre n'insère que des nœuds FRAÎCHEMENT CRÉÉS, donc SANS
  // PARENT : la remontée ne pouvait structurellement jamais rien trouver, et
  // c'était du travail pur perdu sur le chemin le plus chaud du jalon.
  //
  // ⚠️ LE CHIFFRE QUI ÉTAIT ÉCRIT ICI -- « 240 Ko de `<b>` imbriqués : 51 200
  // ms avant, 80 ms après » -- ÉTAIT VRAI AU COMMIT QUI L'A MESURÉ (`b3187a4`,
  // tâche 2) ET FAUX PENDANT TOUT LE RESTE DU JALON. `touch()` n'existait pas
  // encore quand il a été pris ; la tâche 7 (`f0e4041`, la marque monotone)
  // a remis une remontée d'ancêtres par insertion, et la revue finale a
  // mesuré **94 512 ms** sur ces mêmes 240 Ko -- PIRE QU'AVANT LE CORRECTIF
  // QUE CE PARAGRAPHE CÉLÈBRE. Un correctif peut DÉPLACER un défaut au lieu
  // de le retirer, et le commentaire voisin continue de dire le contraire.
  // Ce qui borne le coût aujourd'hui est `TreeBuilder::kMaxProfondeur`, pas
  // cette ligne-ci : 240 Ko de `<b>` imbriqués coûtent **332,9 ms**, et le
  // coût est redevenu LINÉAIRE (mesuré : 20 607 881 pas à 80 000 niveaux
  // demandés, contre 3 200 760 032 sans plafond). NE PAS RECOPIER UN CHIFFRE
  // D'ICI SANS LE REJOUER : c'est exactement ce qui a produit le mensonge.
  // ⚠️ LA PRÉCONDITION PORTE SUR LES ENFANTS DE `child`, JAMAIS SUR SON PARENT,
  // ET C'EST LA CORRECTION D'UN DÉFAUT QUE J'AI MOI-MÊME INTRODUIT (constat
  // N-C1). La première rédaction court-circuitait sur
  // `doc_.slots_[child.index].parent.valid()`, sous la prémisse -- FAUSSE --
  // qu'« un nœud sans parent ne peut être l'ancêtre propre de personne ».
  // Elle confond N'AVOIR PAS DE PARENT et N'AVOIR PAS DE DESCENDANTS : `remove()`
  // détache du parent mais GARDE tout le sous-arbre (c'est la sémantique du DOM,
  // et c'est ce que web_dom_removing_a_child_detaches_it_and_keeps_it_alive
  // fige). Une racine DÉTACHÉE conserve donc ses descendants, et l'insérer SOUS
  // l'un d'eux rouvrait exactement le cycle de C1 -- mesuré : `=1` là où
  // f891d4d rendait `=0`, puis `timeout 5` -> rc=124 dans is_ancestor_or_self()
  // elle-même, sans aucune consultation d'Interrupt.
  //
  // LA BONNE PRÉCONDITION EST EXACTE, pas seulement sûre : is_ancestor_or_self()
  // ne peut rendre vrai que dans deux cas, et ils sont couverts un par un.
  //   - `child == parent` : traité par la ligne du dessus, et il est le SEUL cas
  //     qu'un nœud SANS ENFANT peut atteindre ;
  //   - `child` ancêtre PROPRE de `parent` : la remontée doit alors passer par un
  //     ENFANT de `child`, donc `child` en a au moins un.
  // Sauter la remontée quand `child` n'a pas d'enfant ne change donc AUCUN
  // verdict -- c'est une équivalence, pas une approximation --, et le
  // constructeur d'arbre, qui n'insère que des nœuds fraîchement créés et donc
  // sans enfant, ne la paie jamais.
  // ⚠️ AUCUN CHIFFRE ICI, DÉLIBÉRÉMENT : celui qui y était (« de 51 200 ms à
  // quelques dizaines de millisecondes ») a survécu deux tâches à sa propre
  // vérité. Le coût réel du chemin chaud est dominé par `touch()` et borné
  // par `TreeBuilder::kMaxProfondeur` ; les mesures vivent là-bas, à un seul
  // endroit. Cette garde-ci n'a plus de propriété OBSERVABLE à ce coût :
  // voir web_dom_a_deep_chain_keeps_the_cycle_guard_biting, qui le déclare.
  if (child == parent) return false;
  if (doc_.slots_[child.index].first.valid() &&
      is_ancestor_or_self(child, parent)) {
    return false;
  }
  if (before.valid()) {
    if (!doc_.alive(before) || doc_.slots_[before.index].parent != parent) return false;
  }
  // ⚠️ LE SIXIÈME CAS, ABSENT DU CORPS DE LA TÂCHE 2 (constat C1 de la revue),
  // ET IL FABRIQUAIT UN CYCLE. Insérer un nœud AVANT LUI-MÊME est une
  // non-opération -- la norme DOM le dit en toutes lettres (« If
  // referenceChild is node, set referenceChild to node's next sibling »), ce
  // qui replace `child` exactement où il était. Sans cette ligne, `b` et `c`
  // ci-dessous DÉSIGNENT LE MÊME CRÉNEAU : `c.next = before` puis
  // `b.prev = child` écrivent tous deux dans `child`, qui devient SON PROPRE
  // FRÈRE SUIVANT. Tout parcours d'arbre boucle alors POUR TOUJOURS --
  // `Document::child_named()` et `ReadingModeBuilder::gather()`, dont AUCUN ne
  // consulte `Interrupt` : ni Halt::Stopped, ni le budget de 100 ms, ni le
  // superviseur du harnais ne s'appliquent. Mesuré : `timeout 5` -> rc=124.
  // ⚠️ CORRIGÉ À LA TÂCHE 10 : CE PARAGRAPHE NOMMAIT `DomHost::insertBefore`
  // COMME L'APPELANT QUI RENDRAIT CE CYCLE ATTEIGNABLE, « où p.insertBefore(x,
  // x) est un motif ordinaire ». Ce verbe N'EXISTE PAS -- la surface posée par
  // la tâche 10 (host.hpp) n'expose qu'`appendChild`, dont le `before` passé à
  // `insert_before()` est TOUJOURS `kNullNode`, jamais une référence choisie
  // par l'appelant : `p.insertBefore(x, x)` reste HORS DE PORTÉE de DomHost.
  // Ce garde reste donc discriminé comme à la tâche 2, PAR
  // web_dom_inserting_a_child_before_itself_is_a_no_op_and_never_makes_a_cycle
  // (tests/test_web_dom.cpp), pas par un chemin de DomHost.
  // NOTER L'ORDRE : ce refus vient APRÈS la validation de `before`, pour qu'un
  // `child` qui n'est pas déjà enfant de `parent` reste REFUSÉ (faux), et non
  // accepté en silence.
  if (before == child) return true;

  // ⚠️ RELEVÉ AVANT `detach()`, ET C'EST LA MOITIÉ QUI COMPTE : après le
  // détachement, `child.parent` vaut kNullNode et l'ancien parent est perdu.
  const NodeId ancien = doc_.slots_[child.index].parent;

  detach(child);
  Document::Slot& c = doc_.slots_[child.index];
  Document::Slot& p = doc_.slots_[parent.index];
  c.parent = parent;
  if (before.valid()) {
    Document::Slot& b = doc_.slots_[before.index];
    c.prev = b.prev;
    c.next = before;
    if (b.prev.valid()) {
      doc_.slots_[b.prev.index].next = child;
    } else {
      p.first = child;
    }
    b.prev = child;
  } else {
    c.prev = p.last;
    c.next = kNullNode;
    if (p.last.valid()) {
      doc_.slots_[p.last.index].next = child;
    } else {
      p.first = child;
    }
    p.last = child;
  }
  // ⚠️ UNE SEULE RÉVISION POUR LES DEUX PARENTS : c'est CE partage qui fait
  // que la seconde remontée s'arrête à l'ancêtre commun.
  const uint64_t rev = ++doc_.revision_;
  if (ancien.valid()) touch(ancien, rev);
  touch(parent, rev);
  return true;
}

bool Mutation::remove(NodeId child) {
  if (!doc_.alive(child)) return false;
  if (!doc_.slots_[child.index].parent.valid()) return false;
  const NodeId ancien = doc_.slots_[child.index].parent;   // AVANT le dénouage
  detach(child);
  // ⚠️ SUR L'ANCIEN PARENT, JAMAIS SUR L'ENFANT. L'enfant retiré n'a plus de
  // chaîne d'ancêtres à remonter ; le marquer laisserait la boîte de l'ancien
  // parent PROPRE -- c'est-à-dire LE PARAGRAPHE SUPPRIMÉ QUI RESTE À L'ÉCRAN.
  if (ancien.valid()) touch(ancien, ++doc_.revision_);
  return true;
}

// RETIRE UNE CLÉ DE LA TABLE D'IDENTIFIANTS, ET SEULEMENT SI ELLE DÉSIGNE
// ENCORE CE NŒUD-CI. Deux écrivains l'appellent -- set_attr() quand un `id`
// est RÉÉCRIT, destroy() quand le nœud disparaît -- et c'est la même règle :
// on n'efface jamais l'entrée d'un AUTRE élément qui porterait le même
// identifiant (le premier arrivé garde la table, §8.3).
void Mutation::forget_id(NodeId n, const std::string& id) {
  const auto it = doc_.ids_.find(id);
  if (it != doc_.ids_.end() && it->second == n) doc_.ids_.erase(it);
}

bool Mutation::set_attr(NodeId elem, std::string_view name, std::string_view value) {
  Document::Slot* s = doc_.at(elem);
  if (s == nullptr || s->kind != NodeKind::Element) return false;
  bool ecrase = false;
  for (Attr& a : s->attrs) {
    if (a.name == name) {
      // ⚠️ AJOUT AU CORPS DE LA TÂCHE 2 (constat I1 de la revue) : réécrire un
      // `id` laissait l'ANCIENNE clé dans la table. `element_by_id()` re-contrôle
      // `alive()`, mais le nœud est bien VIVANT -- il a seulement changé
      // d'identifiant. `element_by_id("vieux")` rendait donc un élément qui ne
      // porte plus cet identifiant : pas une fuite, une MAUVAISE RÉPONSE.
      // Atteignable dès le J2 par `<body id=a>…<body id=b>` (tree_builder.cpp),
      // qui pose deux fois `id` sur le MÊME élément déjà synthétisé.
      if (name == "id" && a.value != value) forget_id(elem, a.value);
      a.value.assign(value);
      ecrase = true;
      break;
    }
  }
  if (!ecrase) s->attrs.push_back(Attr{std::string(name), std::string(value)});
  // PREMIER ARRIVÉ GAGNE : en analyse par ajout seul, c'est l'ordre d'arbre.
  if (name == "id") doc_.ids_.emplace(std::string(value), elem);
  touch(elem, ++doc_.revision_);
  return true;
}

bool Mutation::append_data(NodeId text_node, std::string_view data, SourceSpan span) {
  Document::Slot* s = doc_.at(text_node);
  if (s == nullptr) return false;
  if (s->kind != NodeKind::Text && s->kind != NodeKind::Comment) return false;
  s->data.append(data);
  // L'ÉTENDUE S'ÉTEND, elle ne se remplace pas : c'est ce qui garde
  // text_in_range() exact sur un texte produit par mille jetons.
  if (s->data.size() == data.size()) s->span.begin = span.begin;
  if (span.end > s->span.end) s->span.end = span.end;
  touch(text_node, ++doc_.revision_);
  return true;
}

bool Mutation::set_data(NodeId node, std::string_view data, SourceSpan span) {
  Document::Slot* s = doc_.at(node);
  if (s == nullptr) return false;
  if (s->kind != NodeKind::Text && s->kind != NodeKind::Comment) return false;
  s->data.assign(data);
  s->span = span;
  touch(node, ++doc_.revision_);
  return true;
}

void Mutation::clear_children(NodeId parent) {
  const Document::Slot* p = doc_.at(parent);
  if (p == nullptr) return;
  while (true) {
    const Document::Slot* q = doc_.at(parent);
    if (q == nullptr || !q->first.valid()) return;
    if (!remove(q->first)) return;  // ne jamais boucler sur un refus
  }
}

bool Mutation::destroy(NodeId node) {
  if (!doc_.alive(node)) return false;
  if (node == doc_.root_) return false;  // le Document lui-même ne se détruit pas
  // MÊME RELEVÉ, MÊME RAISON QUE DANS insert_before() : avant `detach()`.
  const NodeId ancien = doc_.slots_[node.index].parent;
  // ⚠️ ET LA MARQUE EST POSÉE AVANT LA LIBÉRATION DU CRÉNEAU : après, la
  // poignée est morte, `touch()` sort sur son premier `if (!doc_.alive(n))` et
  // la boîte de l'ancien parent resterait PROPRE -- le nœud détruit qui reste
  // à l'écran, exactement le piège de `remove()`.
  if (ancien.valid()) touch(ancien, ++doc_.revision_);
  detach(node);
  Document::Slot& s = doc_.slots_[node.index];
  // LES ENFANTS SURVIVENT, DÉTACHÉS : c'est la sémantique du DOM, et c'est ce
  // qui permettra au J3 qu'un script garde une référence sur un sous-arbre
  // dont le parent vient de disparaître.
  while (s.first.valid()) detach(s.first);
  for (const Attr& a : s.attrs) {
    if (a.name == "id") forget_id(node, a.value);
  }
  s.alive = false;
  s.name.clear();
  s.data.clear();
  s.attrs.clear();
  // LE REBOUCLAGE SAUTE ZÉRO : une gen nulle rendrait valid() faux sur un nœud
  // vivant, donc invisible à tout le moteur.
  ++s.gen;
  if (s.gen == 0) s.gen = 1;
  doc_.free_.push_back(node.index);
  --doc_.live_;
  return true;
}

}  // namespace sshos::web::dom
