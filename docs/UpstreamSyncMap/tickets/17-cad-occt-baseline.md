---
title: CAD geometry kernel — OCCT 7.6 or 8.0.1
status: closed
type: grilling
assignee: "claude-agent"
blocked-by: [14]
---

# CAD geometry kernel — OCCT 7.6 or 8.0.1

## Question

Which OCCT version should the Design/CAD port build against? This fork pins `opencascade/7.6.0`
through a repo recipe (`conan/recipes/opencascade`, used by STEP import). Upstream's head CAD code
was edited for **8.0.1** by `78a4f2867c` #16089. Graduated from
[ticket 14](14-design-cad.md#resolution).

## Options to settle

1. **Bump to 8.0.1.** Conan Center carries `opencascade/8.0.1`. Then decide whether to keep the
   repo recipe (it carries two 7.5-era C++17/20 patches) or move to Conan Center's. Rule 8 permits
   the move because it unblocks a pick. The cost: `conan/conan.lock` is re-resolved, STEP import
   changes underneath (upstream needed `8790b07773` #16290 for missing chamfers and `cdd695117f`
   #17720 for a cone-seam fix after the bump), and the whole OCCT graph is rebuilt.
2. **Stay on 7.6.0.** Port the head CAD files, then reverse #16089's CAD hunks back to the 7.6
   API. Every such hunk is permanent fork surface (rule 4).
3. **Port at the pre-#16089 state.** This forfeits every CAD fix after 2026-10-04.

## Resolution

Resolved 2026-11-30, grilling with the user. **Bump OCCT 7.6.0 → 8.0.1, using Conan Center's
recipe, inside [ticket 19](19-cad-document-model.md) as its first step.**

- **Why 8.0.1.** 71 CAD commits after #16089 are written against 8.0.1 (counted on
  `src/libslic3r/CAD` and `src/slic3r/GUI/CAD`). #16089 replaced
  `catch (const Standard_Failure&)` with `catch (const std::exception&)`. In the pinned 7.6.0
  headers, `Standard_Failure` derives from `Standard_Transient`, not from `std::exception`. So on
  7.6, every catch site #16089 changed would let OCCT failures escape and terminate the app.
  Reversing that means a crash-prone audit and permanent fork surface. Rule 8 permits the move
  because it unblocks a pick.
- **Recipe.** Conan Center's `opencascade/8.0.1`. Delete `conan/recipes/opencascade` if Conan
  Center's recipe builds with the fork's options (`shared=False`, `with_tk=False`). Fall back to
  a repo recipe only if it does not.
- **Where.** Inside ticket 19, not in a ticket of its own (user's choice). One PR therefore
  carries a dependency move together with CAD, and ticket 19's verification adds a STEP-import
  walkthrough.
- **What travels with the bump:**
  - #16089's non-CAD hunks: `Format/STEP.cpp/.hpp`, `Format/svg.cpp` and `Shape/TextShape.cpp`
    (the fork's `STEP.*` and `TextShape.cpp` are unchanged since the base).
  - The post-bump STEP fixes `8790b07773` #16290 (missing chamfers) and `cdd695117f` #17720
    (cone-seam pcurve).
  - A re-resolved `conan/conan.lock`.
- The "compile against 7.6 and count errors" fact was not needed: the `Standard_Failure`
  semantics settled it.
