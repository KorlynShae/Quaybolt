// A real executable with the game filename, independent of coreutils dispatch.
#include <chrono>
#include <cstdlib>
#include <thread>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    std::this_thread::sleep_for(std::chrono::duration<double>(std::atof(argv[1])));
    return 0;
}
