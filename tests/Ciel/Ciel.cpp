#include <catch2/catch_session.hpp>

int main(int argc, char* argv[]) {
    // global init here when necessary
    int result = Catch::Session().run(argc, argv);
    return result;
}