// src/web/js/opcode.hpp -- LE JEU D'INSTRUCTIONS DE LA PHASE A, liste CLOSE.
// La pile avant → après de chaque opcode est documentée dans le plan de la
// tâche 6 ; un opérande u32 est en PETIT-BOUTIEN sur quatre octets, u8 sur
// un ; une CIBLE de saut est un décalage ABSOLU dans le code du Chunk.
#pragma once
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace sshos::web::js {

enum class Op : uint8_t {
  Undef, Null, True, False, Const, Pop, Dup, Dup2, Insert,
  GetName, GetNameCall, TypeofName, SetName, DeleteName, DeclLexical, InitLexical,
  GetProp, SetProp, GetElem, SetElem, DeleteProp, DeleteElem, In, InstanceOf,
  Add, Sub, Mul, Div, Mod, Shl, Shr, Ushr, BitAnd, BitOr, BitXor,
  Neg, ToNumber, BitNot, Not, Typeof, Inc, Dec, ToStringOp,
  Eq, Ne, StrictEq, StrictNe, Lt, Gt, Le, Ge,
  Jump, JumpIfFalse, JumpIfTrue, JumpIfFalseKeep, JumpIfTrueKeep,
  Call, CallEval, New, Return, Throw, This,
  NewObject, NewArray, InitElem, SetArrayLength, InitProp, InitGetter, InitSetter,
  Closure, PushBlockScope, PushWith, PopScope,
  TryBegin, TryEnd, PushCatchScope, ForInPrepare, ForInNext,
  SetCompletion, End,
  // Tâche 8, ajouté EN FIN (les valeurs des opcodes précédents ne bougent pas) :
  // remplace le maillon déclaratif courant par une COPIE -- la liaison PAR
  // ITÉRATION de `for (let i…)`. Pile : → (rien).
  RenewBlockScope,
  // Tâche 11d, EN FIN (les valeurs des précédents ne bougent pas). Aucun opérande.
  // Pile de SA trame : this a1…an -> r. « Appelle trames_.back().callee avec le
  // receveur dans la case base_pile et les arguments au-dessus » -- puis
  // `Return`. Le seul code du Chunk Vm::tremplin_.
  Tremplin,
  // Tâche 12a, EN FIN. U32U8 : u32 = NativeId, u8 = argc. Pile : a1…an -> r. Le
  // natif (porteur Intrinseque) est appelé avec un receveur undefined HORS PILE,
  // ses arguments convertis EN PLACE, comme ceux de Call. N'existe que dans le
  // Chunk d'amorce : `%nom(…)` n'est analysé qu'en mode amorce (§12.4).
  CallIntrinsic,
  // Satellite R4a, EN FIN. NewRegex u32 : instancie le motif u32 du Chunk
  // COURANT (Chunk::motifs) -- un objet NEUF à chaque évaluation (ES5.1 §7.8.5).
  // Pile : → r.
  NewRegex,
  kCount
};

// ⚠️ U32U8 : DÉFAUT DU PLAN CORRIGÉ. `DeclLexical` porte DEUX opérandes (u32
// nom, u8 const) et la table n'avait qu'une forme par opcode : avec U32 seul,
// op_length rendait 5 et le décodeur lisait l'octet `const` comme l'opcode
// suivant -- exactement le défaut que la taille déduite ci-dessous existe pour
// fermer, rouvert par une autre porte.
enum class Operande : uint8_t { Aucun, U8, U32, U32U8 };
struct OpInfo { std::string_view nom; Operande operande; };

// ⚠️ TABLEAU C À TAILLE DÉDUITE DE L'INITIALISATEUR (§6.3 de la spec) : avec
// std::array<OpInfo, Op::kCount> l'assertion ci-dessous serait TAUTOLOGIQUE --
// mesuré : trois opcodes, deux lignes, elle passait, et l'opcode surnuméraire
// recevait operande == Aucun, donc le décodeur lisait son opérande comme
// l'opcode suivant.
inline constexpr OpInfo kOpInfo[] = {
  {"Undef", Operande::Aucun}, {"Null", Operande::Aucun}, {"True", Operande::Aucun},
  {"False", Operande::Aucun}, {"Const", Operande::U32}, {"Pop", Operande::Aucun},
  {"Dup", Operande::Aucun}, {"Dup2", Operande::Aucun}, {"Insert", Operande::U8},
  {"GetName", Operande::U32}, {"GetNameCall", Operande::U32}, {"TypeofName", Operande::U32},
  {"SetName", Operande::U32}, {"DeleteName", Operande::U32}, {"DeclLexical", Operande::U32U8},
  {"InitLexical", Operande::U32},
  {"GetProp", Operande::U32}, {"SetProp", Operande::U32}, {"GetElem", Operande::Aucun},
  {"SetElem", Operande::Aucun}, {"DeleteProp", Operande::U32}, {"DeleteElem", Operande::Aucun},
  {"In", Operande::Aucun}, {"InstanceOf", Operande::Aucun},
  {"Add", Operande::Aucun}, {"Sub", Operande::Aucun}, {"Mul", Operande::Aucun},
  {"Div", Operande::Aucun}, {"Mod", Operande::Aucun}, {"Shl", Operande::Aucun},
  {"Shr", Operande::Aucun}, {"Ushr", Operande::Aucun}, {"BitAnd", Operande::Aucun},
  {"BitOr", Operande::Aucun}, {"BitXor", Operande::Aucun},
  {"Neg", Operande::Aucun}, {"ToNumber", Operande::Aucun}, {"BitNot", Operande::Aucun},
  {"Not", Operande::Aucun}, {"Typeof", Operande::Aucun}, {"Inc", Operande::Aucun},
  {"Dec", Operande::Aucun}, {"ToStringOp", Operande::Aucun},
  {"Eq", Operande::Aucun}, {"Ne", Operande::Aucun}, {"StrictEq", Operande::Aucun},
  {"StrictNe", Operande::Aucun}, {"Lt", Operande::Aucun}, {"Gt", Operande::Aucun},
  {"Le", Operande::Aucun}, {"Ge", Operande::Aucun},
  {"Jump", Operande::U32}, {"JumpIfFalse", Operande::U32}, {"JumpIfTrue", Operande::U32},
  {"JumpIfFalseKeep", Operande::U32}, {"JumpIfTrueKeep", Operande::U32},
  {"Call", Operande::U8}, {"CallEval", Operande::U8}, {"New", Operande::U8},
  {"Return", Operande::Aucun}, {"Throw", Operande::Aucun}, {"This", Operande::Aucun},
  {"NewObject", Operande::Aucun}, {"NewArray", Operande::Aucun}, {"InitElem", Operande::U32},
  {"SetArrayLength", Operande::U32}, {"InitProp", Operande::U32}, {"InitGetter", Operande::U32},
  {"InitSetter", Operande::U32},
  {"Closure", Operande::U32}, {"PushBlockScope", Operande::Aucun}, {"PushWith", Operande::Aucun},
  {"PopScope", Operande::Aucun},
  {"TryBegin", Operande::U32}, {"TryEnd", Operande::Aucun}, {"PushCatchScope", Operande::U32},
  {"ForInPrepare", Operande::Aucun}, {"ForInNext", Operande::U32},
  {"SetCompletion", Operande::Aucun}, {"End", Operande::Aucun},
  {"RenewBlockScope", Operande::Aucun}, {"Tremplin", Operande::Aucun},
  {"CallIntrinsic", Operande::U32U8},
  {"NewRegex", Operande::U32},
};
static_assert(std::size(kOpInfo) == static_cast<size_t>(Op::kCount),
              "un opcode neuf sans sa ligne de table NE COMPILE PAS");
inline constexpr size_t kOpCount = static_cast<size_t>(Op::kCount);

// ⚠️ L'ORDRE DES LIGNES. La taille déduite ferme la ligne MANQUANTE, pas deux
// lignes INVERSÉES : `Jump` et `Call` échangés compileraient, et le décodeur
// lirait un opérande u32 là où il n'y en a qu'un u8. Chaque opcode À OPÉRANDE
// vérifie donc que sa ligne porte SON nom (ceux sans opérande se décodent de
// même longueur, une inversion entre eux ne fausse que le désassemblage).
constexpr bool op_porte_son_nom(Op op, std::string_view nom) { return kOpInfo[static_cast<size_t>(op)].nom == nom; }
static_assert(op_porte_son_nom(Op::Const, "Const"));
static_assert(op_porte_son_nom(Op::Insert, "Insert"));
static_assert(op_porte_son_nom(Op::GetName, "GetName"));
static_assert(op_porte_son_nom(Op::GetNameCall, "GetNameCall"));
static_assert(op_porte_son_nom(Op::TypeofName, "TypeofName"));
static_assert(op_porte_son_nom(Op::SetName, "SetName"));
static_assert(op_porte_son_nom(Op::DeleteName, "DeleteName"));
static_assert(op_porte_son_nom(Op::DeclLexical, "DeclLexical"));
static_assert(op_porte_son_nom(Op::InitLexical, "InitLexical"));
static_assert(op_porte_son_nom(Op::GetProp, "GetProp"));
static_assert(op_porte_son_nom(Op::SetProp, "SetProp"));
static_assert(op_porte_son_nom(Op::DeleteProp, "DeleteProp"));
static_assert(op_porte_son_nom(Op::Jump, "Jump"));
static_assert(op_porte_son_nom(Op::JumpIfFalse, "JumpIfFalse"));
static_assert(op_porte_son_nom(Op::JumpIfTrue, "JumpIfTrue"));
static_assert(op_porte_son_nom(Op::JumpIfFalseKeep, "JumpIfFalseKeep"));
static_assert(op_porte_son_nom(Op::JumpIfTrueKeep, "JumpIfTrueKeep"));
static_assert(op_porte_son_nom(Op::Call, "Call"));
static_assert(op_porte_son_nom(Op::CallEval, "CallEval"));
static_assert(op_porte_son_nom(Op::New, "New"));
static_assert(op_porte_son_nom(Op::InitElem, "InitElem"));
static_assert(op_porte_son_nom(Op::SetArrayLength, "SetArrayLength"));
static_assert(op_porte_son_nom(Op::InitProp, "InitProp"));
static_assert(op_porte_son_nom(Op::InitGetter, "InitGetter"));
static_assert(op_porte_son_nom(Op::InitSetter, "InitSetter"));
static_assert(op_porte_son_nom(Op::Closure, "Closure"));
static_assert(op_porte_son_nom(Op::TryBegin, "TryBegin"));
static_assert(op_porte_son_nom(Op::PushCatchScope, "PushCatchScope"));
static_assert(op_porte_son_nom(Op::ForInNext, "ForInNext"));
static_assert(op_porte_son_nom(Op::Undef, "Undef") && op_porte_son_nom(Op::End, "End"));
static_assert(op_porte_son_nom(Op::RenewBlockScope, "RenewBlockScope"));
static_assert(op_porte_son_nom(Op::Tremplin, "Tremplin"));
static_assert(op_porte_son_nom(Op::CallIntrinsic, "CallIntrinsic"));
// La DERNIÈRE ligne : elle seule dit que la table finit bien là où
// l'énumération finit (tâche 8 ; Tremplin en 11d ; CallIntrinsic en 12a ;
// NewRegex depuis le satellite R4a -- à opérande ET dernière ligne).
static_assert(op_porte_son_nom(Op::NewRegex, "NewRegex"));

// La longueur totale d'une instruction (opcode + opérande).
[[nodiscard]] constexpr size_t op_length(Op op) {
  switch (kOpInfo[static_cast<size_t>(op)].operande) {
    case Operande::Aucun: return 1;
    case Operande::U8: return 2;
    case Operande::U32: return 5;
    case Operande::U32U8: return 6;
  }
  return 1;
}

}  // namespace sshos::web::js
