#include "common/proto.hpp"

#include <cstring>

#include "common/wirebuf.hpp"

namespace sshos {
namespace {

enum class Tag : uint8_t {
  Hello = 1, Welcome = 2, Incompatible = 3, Detached = 4,
  Input = 5, Resize = 6, Frame = 7,
};

std::string body_of(const Msg& m, Tag& tag) {
  std::string b;
  ByteSink w(b);
  if (const auto* h = std::get_if<Hello>(&m)) {
    tag = Tag::Hello;
    w.u32(h->build_id);
    w.u16(h->cols);
    w.u16(h->rows);
    w.str(h->term);
    w.str(h->colorterm);
    w.u8(h->utf8 ? 1 : 0);
    w.u32(static_cast<uint32_t>(h->env.size()));
    for (const auto& [k, v] : h->env) { w.str(k); w.str(v); }
  } else if (std::get_if<Welcome>(&m) != nullptr) {
    tag = Tag::Welcome;
  } else if (const auto* x = std::get_if<Incompatible>(&m)) {
    tag = Tag::Incompatible;
    w.str(x->reason);
  } else if (const auto* x = std::get_if<Detached>(&m)) {
    tag = Tag::Detached;
    w.str(x->reason);
  } else if (const auto* x = std::get_if<Input>(&m)) {
    tag = Tag::Input;
    w.str(x->bytes);
  } else if (const auto* x = std::get_if<Resize>(&m)) {
    tag = Tag::Resize;
    w.u16(x->cols);
    w.u16(x->rows);
  } else {
    tag = Tag::Frame;
    w.str(std::get<FrameMsg>(m).ansi);
  }
  return b;
}

}  // namespace

std::string encode(const Msg& m) {
  Tag tag = Tag::Welcome;
  const std::string body = body_of(m, tag);
  std::string out;
  ByteSink w(out);
  w.u8(static_cast<uint8_t>(tag));
  w.u32(static_cast<uint32_t>(body.size()));
  out += body;
  return out;
}

void Decoder::feed(std::string_view bytes) { frames_.feed(bytes); }

// Voir FrameReader::compact() (framing.cpp) : seuil de capacité au-delà
// duquel un tampon entièrement drainé rend sa mémoire au lieu de la garder
// en réserve. Calé sur kMaxBufferBytes lui-même plutôt qu'une valeur
// arbitraire : le trafic ordinaire ("recevoir un morceau, le vider, tampon
// vide" à chaque lecture, voir feed()/compact()) ne fait jamais grossir la
// capacité physique jusqu'à ce plafond — les messages réels font quelques
// centaines d'octets à quelques kilooctets. Si la capacité l'atteint ou le
// dépasse, c'est forcément soit un message légal de taille maximale
// assemblé sur de nombreux feed() (rare — voir kMaxMessageBytes), soit
// l'épisode adversarial documenté au commentaire de kMaxBufferBytes
// (proto.hpp) où buf_.size() a été poussé jusqu'à ~2x ce plafond par un
// cadencement délibéré côté pair. Dans les deux cas, ce n'est pas le
// chemin courant, et la mémoire mérite d'être rendue plutôt que de rester
// figée pour le reste de la vie du Decoder. C'est cette valeur-là,
// kMaxBufferBytes, que proto.hpp passe comme troisième champ de
// FrameLimits au constructeur de frames_.
std::optional<Msg> Decoder::next() {
  for (;;) {
    const std::optional<Frame> f = frames_.peek();
    if (!f) return std::nullopt;

    ByteReader r(f->body);
    std::optional<Msg> out;
    bool known_tag = true;

    switch (static_cast<Tag>(f->tag)) {
      case Tag::Hello: {
        Hello h;
        h.build_id = r.u32();
        h.cols = r.u16();
        h.rows = r.u16();
        h.term = r.str();
        h.colorterm = r.str();
        h.utf8 = r.u8() != 0;
        const uint32_t n = r.u32();
        for (uint32_t k = 0; k < n && r.ok(); ++k) {
          std::string key = r.str();
          h.env.emplace_back(std::move(key), r.str());
        }
        out = Msg{std::move(h)};
        break;
      }
      case Tag::Welcome: out = Msg{Welcome{}}; break;
      case Tag::Incompatible: out = Msg{Incompatible{r.str()}}; break;
      case Tag::Detached: out = Msg{Detached{r.str()}}; break;
      case Tag::Input: out = Msg{Input{r.str()}}; break;
      case Tag::Resize: { Resize z; z.cols = r.u16(); z.rows = r.u16(); out = Msg{z}; break; }
      case Tag::Frame: out = Msg{FrameMsg{r.str()}}; break;
      default:
        // Tag inconnu : sauté-et-continué, pas une violation. La
        // compatibilité ascendante est voulue (une version future peut
        // ajouter un message que ce décodeur ne connaît pas encore). La
        // tension symétrique — une version future ajoutant un CHAMP à un
        // message CONNU — n'est pas résolue ici : elle l'est déjà par
        // kBuildId au handshake (Hello/Incompatible), qui refuse
        // proprement une session trop récente au lieu de laisser un
        // vieux décodeur deviner ce qu'il ne comprend pas. Ce n'est donc
        // pas ce commentaire qu'il faut modifier pour « permettre » un
        // champ de plus sur un tag connu : c'est le tag connu qui doit
        // rester strict, et kBuildId qui absorbe l'évolution.
        known_tag = false;
        break;
    }

    if (!known_tag) {
      frames_.consume();
      continue;  // ne pas s'arreter sur un message deliberement ignore
    }

    // Un tag connu dont le corps ment sur ses propres longueurs internes, ou
    // qui laisse des octets non consommes dans l'enveloppe qu'il a lui-meme
    // declaree, est un pair qui viole le protocole qu'il pretend parler. Ce
    // n'est pas un trou de compatibilite : on ne devine pas ce qu'il voulait
    // dire, on ferme.
    if (!r.exhausted()) {
      frames_.fail();
      return std::nullopt;
    }

    frames_.consume();
    return out;
  }
}

}  // namespace sshos
