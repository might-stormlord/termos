// src/web/js/js.hpp -- LA FAÇADE. Le SEUL en-tête de web/js qu'un test inclut
// (règle de couches des tests, tâche 1). Chaque tâche y ajoute ses en-têtes.
#pragma once
#include "web/js/ast.hpp"
#include "web/js/ast_parser.hpp"
#include "web/js/bornes.hpp"
#include "web/js/casse.hpp"
#include "web/js/chunk.hpp"
#include "web/js/compiler.hpp"
#include "web/js/frame.hpp"
#include "web/js/heap.hpp"
#include "web/js/lexer.hpp"
#include "web/js/number.hpp"
#include "web/js/object.hpp"
#include "web/js/opcode.hpp"
#include "web/js/regex/regex.hpp"
#include "web/js/string.hpp"
#include "web/js/value.hpp"
#include "web/js/vm.hpp"
