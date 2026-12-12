#include <iostream>
#include <rime_ime/control.hpp>
#include <string_view>

int main(int argc, char **argv) {
    const bool status = argc == 1 || (argc == 2 && std::string_view(argv[1]) == "status");
    const bool config = argc == 3 && std::string_view(argv[1]) == "config" &&
                        std::string_view(argv[2]) == "get";
    if (!status && !config) {
        std::cerr << "Usage: r-ime-control-example [status | config get]\n";
        return 2;
    }
    try {
        rime_ime::ControlClient control;
        const auto reply = status ? control.status() : control.configuration();
        std::cout << reply.dump() << '\n';
        return 0;
    } catch (const rime_ime::ControlError &error) {
        const rime_ime::Json reply = {
            {"version", 1},
            {"ok", false},
            {"error", {{"code", error.code()}, {"message", error.what()}}},
            {"sessions_invalidated", error.sessions_invalidated()}};
        std::cout << reply.dump(-1, ' ', false, rime_ime::Json::error_handler_t::replace) << '\n';
        return 1;
    }
}
