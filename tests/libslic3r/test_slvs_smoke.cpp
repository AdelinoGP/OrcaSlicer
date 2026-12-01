// Smoke test for the vendored SolveSpace solver (deps_src/SLVS), proved in isolation before
// the Design/CAD code that depends on it lands (UpstreamSyncMap ticket 14, sequencing step 1).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <slvs.h>

#include <cmath>
#include <vector>

namespace {

// Point A is fixed at the origin (group 1); point B (group 2) starts at (3, 4, 0) and is
// solved. Each entry of `distances` adds one point-point distance constraint between them.
struct TwoPoints
{
    std::vector<Slvs_Param>       params;
    std::vector<Slvs_Entity>      entities;
    std::vector<Slvs_Constraint>  constraints;
    std::vector<Slvs_hConstraint> failed;
    Slvs_System                   sys{};

    explicit TwoPoints(const std::vector<double> &distances)
    {
        const Slvs_hGroup fixed = 1, solved = 2;
        params   = {Slvs_MakeParam(1, fixed, 0.), Slvs_MakeParam(2, fixed, 0.), Slvs_MakeParam(3, fixed, 0.),
                    Slvs_MakeParam(4, solved, 3.), Slvs_MakeParam(5, solved, 4.), Slvs_MakeParam(6, solved, 0.)};
        entities = {Slvs_MakePoint3d(101, fixed, 1, 2, 3), Slvs_MakePoint3d(102, solved, 4, 5, 6)};
        Slvs_hConstraint h = 1;
        for (double d : distances)
            constraints.push_back(Slvs_MakeConstraint(h++, solved, SLVS_C_PT_PT_DISTANCE, SLVS_FREE_IN_3D, d, 101, 102, 0, 0));
        failed.resize(constraints.size());

        sys.param            = params.data();
        sys.params           = int(params.size());
        sys.entity           = entities.data();
        sys.entities         = int(entities.size());
        sys.constraint       = constraints.data();
        sys.constraints      = int(constraints.size());
        sys.failed           = failed.data();
        sys.faileds          = int(failed.size());
        sys.calculateFaileds = 1;
        Slvs_Solve(&sys, solved);
    }

    double distance() const { return std::sqrt(params[3].val * params[3].val + params[4].val * params[4].val + params[5].val * params[5].val); }
};

} // namespace

TEST_CASE("SLVS solves a single point-point distance", "[SLVS]")
{
    TwoPoints s({10.});
    REQUIRE(s.sys.result == SLVS_RESULT_OKAY);
    CHECK_THAT(s.distance(), Catch::Matchers::WithinAbs(10., 1e-6));
    // A point free in 3D held at one distance from a fixed point keeps two degrees of freedom.
    CHECK(s.sys.dof == 2);
    // The fixed group is not touched.
    CHECK(s.params[0].val == 0.);
    CHECK(s.params[1].val == 0.);
    CHECK(s.params[2].val == 0.);
}

TEST_CASE("SLVS refuses contradictory constraints and names them", "[SLVS]")
{
    TwoPoints s({10., 20.});
    REQUIRE(s.sys.result == SLVS_RESULT_INCONSISTENT);
    CHECK(s.sys.faileds >= 1);
}
