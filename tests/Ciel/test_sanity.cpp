#include <catch2/catch_all.hpp>

TEST_CASE("verification de l'environnement de test", "[setup]") {
    REQUIRE(1 + 1 == 2);
}