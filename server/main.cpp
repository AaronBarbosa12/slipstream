#include <CLI/CLI.hpp>
#include <iostream>

#include "config.h"
#include <CLI/CLI.hpp>
#include <iostream>
#include <latch>
#include <thread>

#include "../clients/clients.h"
#include "../lib/networking.h"
#include "config.h"
#include "server.h"

int main(int argc, char* argv[]) {
    CLI::App app{"Slipstream Trading Server"};

    Config config{};

    app.add_option("--symbol",
                   config.symbol, // target where the parsed value is stored
                   "Instrument to trade")
        ->required();

    // app.add_option("--max-quantity", config.maxQuantity)
    //     ->required();
    //
    // app.add_option("--participation-cap", config.participationCap)
    //     ->required();
    //
    app.add_option("--vwap-window-ms", config.vwapWindowMs)->required();

    // app.add_option("--band-bps", config.bandBps)
    //     ->required();

    // app.add_option("--md-host", config.mdHost)
    //     ->required();
    //
    // app.add_option("--md-port", config.mdPort)
    //     ->check(CLI::Range(1, 65535))
    //     ->required();
    //
    // app.add_option("--oe-host", config.oeHost)
    //     ->required();
    //
    // app.add_option("--oe-port", config.oePort)
    //     ->check(CLI::Range(1, 65535))
    //     ->required();
    //
    // app.add_option("--transport", config.transport)
    //     ->check(CLI::IsMember({"tcp"}))
    //     ->required();

    CLI11_PARSE(app, argc, argv);

    std::latch serverListeningForConnections{2}; // thread-safe, no mutex need needed
    SlipstreamServer server(config.vwapWindowMs);
    std::jthread serverThread(&SlipstreamServer::run, &server,
                              std::ref(serverListeningForConnections));

    serverListeningForConnections.wait();

    {
        // TCPTransportStrategy owns the client sockets - want to make sure they
        // also get deleted when the clients disconnect. Hence the nested scope here
        TCPTransportStrategy<Quote> marketDataTransportStrategy{marketDataListenerHost,
                                                                marketDataListenerPort};
        TCPTransportStrategy<Trade> orderEntryTransportStrategy{orderEntryListenerHost,
                                                                orderEntryListenerPort};
        MessageClients clients{
            config.symbol,
            marketDataTransportStrategy,
            orderEntryTransportStrategy,
        };
        std::jthread clientThread(&MessageClients::run, &clients);
        clientThread.join();
    }
    serverThread.join();

    return 0;
}
