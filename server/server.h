#ifndef SLIPSTREAM_SERVER_H
#define SLIPSTREAM_SERVER_H

#include <condition_variable>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <arpa/inet.h>// For networking operations
#include "../lib/networking.h"
#include <iostream>
#include <poll.h>
#include <thread>

constexpr int MARKET_DATA_SOCKET_INT = 0;
constexpr int ORDER_ENTRY_SOCKET_INT = 1;

class SlipstreamServer {
private:
    // Sockets responsible for exchanging actual data
    Socket marketDataSocket;
    Socket orderEntrySocket;
    pollfd listeningSockets[2]{};

    [[nodiscard]] static Socket createListeningSocket(std::string_view host, uint16_t port) {
        /*
         * Create a listening port which accepts incoming connections.
         * Does not exchange application data with clients.
         *
         * socket() returns a file descriptor - unique int that identifies the socket.
         * this will be passed into subsequent functions to tell the OS which socket
         * we're referring to
         *
         * A socket is just an abstraction used for representing a connection *endpoint*
         * You can assign a socket to a given IP address and port
         * Note: A socket can exist without an established connection. A connection (which
         * we will establish later) - allows us to exchange actual data
         */
        Socket listeningSocket(
            socket(
                AF_INET, //address family - we'll uniquely identify endpoints using (ipv4 + port #)
                SOCK_STREAM, // reliable, ordered bytestream
                IPPROTO_TCP // use TCP TODO: implement UDP, GRPC
                )
        );

        if (listeningSocket.get() == -1) {
            throwSocketError("Failed to create socket");
        }

        // Bind socket to IP + port
        sockaddr_in socketAddr{}; // Struct holding an IPv4 address and port.
        // Only stores addressing information; cannot send or receive data.
        // The socket itself is the OS-managed communication endpoint.
        socketAddr.sin_family = AF_INET; // specify ipv4
        // bind to the loopback address - only clients on this machine may connect
        socketAddr.sin_addr.s_addr = inet_addr(host.data()); // input expects a c style string
        // Convert the 16-bit port number from host byte order
        // to network byte order (big-endian).
        socketAddr.sin_port = htons(port);

        if (bind(
            listeningSocket.get(),
            reinterpret_cast<sockaddr*>(&socketAddr),
            sizeof(socketAddr)) == -1) {
                // Note: we cast our IPv4-specific address pointer to the generic
                // socket address pointer type expected by bind().
                // The underlying sockaddr_in structure remains unchanged.
                // Not possible to static cast - as the both types are unrelated and have no defined conversion
                throwSocketError("Could not bind server socket");
            }

        // listen for incoming connections
        // The OS maintains a queue of pending connections
        if (listen(listeningSocket.get(),1) < 0) { // 1 because each client has it's own port/host - as per the guidelines
            throwSocketError("Could not listen on server socket");
        }
        return listeningSocket;
    }

    [[nodiscard]] static Socket createDataExchangeSocket(const Socket& listeningSocket) {
        /*
         * Waits for an incoming TCP connection and returns a new socket
         * dedicated to exchanging data with the connected client.
         *
         * The original listening socket remains open and can accept additional
         * connections on the same local IP address and port.
         *
         * The connected socket maintains its own send and receive buffers,
         * sequence numbers, and TCP connection state.
         */

        // Accept an incoming client connection.
        // accept takes a connection from the queue and returns a new socket dedicated to communicating with that client.
        // We pass nullptr for the last two arguments because we don't need to retrieve the client's remote IP address or port.
        const int clientSocket = accept( // used to send and receive data with this particular client
            listeningSocket.get(),   // Which listening socket to accept from
            nullptr,                // Where the OS should write the remote IP and port
            nullptr                 // How much memory is available in clientAddr. OS updates this with the actual address size.
        );

        if (clientSocket == -1) {
            throwSocketError("Failed to accept client connection");
        }
        return Socket(clientSocket);
    }

    //  void pollSocketStates(){
    //     while (true) {
    //         std::lock_guard<std::mutex> lock(pollMutex);
    //         const int pollResult = poll(
    //             listeningSockets, // Array of sockets we're monitoring
    //             2, //Number of sockets
    //             500); // Wait up to 500 milliseconds
    //
    //         if (pollResult == 0) {
    //             // Timeout expired
    //             // Return to beginning of the loop and see if a
    //             // stop was requested
    //             throwSocketError("Poll timed out");
    //         }
    //         if (listeningSockets[MARKET_DATA_SOCKET_INT].revents & POLLIN){
    //             // std::clog << "Trade Ready for processing" << '\n';
    //             marketDataCondition.notify_all();
    //         }
    //         if (listeningSockets[ORDER_ENTRY_SOCKET_INT].revents & POLLIN) {
    //             // std::clog << "Quote Ready for processing" << '\n';
    //             orderEntryCondition.notify_all();
    //         }
    //     }
    // }
     void establishServerClientConnections(const Socket& marketDataListenerSocket, const Socket& orderEntryListenerSocket) {
        listeningSockets[MARKET_DATA_SOCKET_INT].fd = marketDataListenerSocket.get();
        listeningSockets[MARKET_DATA_SOCKET_INT].events = POLLIN;

        listeningSockets[ORDER_ENTRY_SOCKET_INT].fd = orderEntryListenerSocket.get();
        listeningSockets[ORDER_ENTRY_SOCKET_INT].events = POLLIN;

        std::clog << "Attempting to connect to clients" << '\n';
        while (marketDataSocket.get() == -1 || orderEntrySocket.get() == -1) {
            const int result = poll(
                listeningSockets, // Array of sockets we're monitoring
                2, //Number of sockets
                500); // Wait up to 500 milliseconds

            if (result == 0) {
                // Timeout expired
                // Return to beginning of the loop and see if a
                // stop was requested
                throwSocketError("Poll timed out");
            }

            if (marketDataSocket.get() == -1 && (listeningSockets[MARKET_DATA_SOCKET_INT].revents & POLLIN)){
                // Accept Market Data messages
                marketDataSocket = createDataExchangeSocket(marketDataListenerSocket);
                std::clog << "Successfully connected to MarketData Client" << '\n';
            }

            if (orderEntrySocket.get() == -1 && (listeningSockets[ORDER_ENTRY_SOCKET_INT].revents & POLLIN)) {
                // Accept order entry messages
                orderEntrySocket = createDataExchangeSocket(orderEntryListenerSocket);
                std::clog << "Successfully connected to OrderEntry Client" << '\n';
            }
        }
        // start listening to the newly establish sockets
        listeningSockets[MARKET_DATA_SOCKET_INT].fd = marketDataSocket.get();
        listeningSockets[MARKET_DATA_SOCKET_INT].events = POLLIN;

        listeningSockets[ORDER_ENTRY_SOCKET_INT].fd = orderEntrySocket.get();
        listeningSockets[ORDER_ENTRY_SOCKET_INT].events = POLLIN;
    }

    void processIncomingMessages(std::stop_token stopToken) {
        TCPByteStream marketDataByteStream{marketDataSocket};
        ByteStreamHandler marketDataByteStreamHandler(&marketDataByteStream);

        // std::jthread marketDataByteStreamThread(
        //     &ByteStreamHandler::start,
        //     &marketDataByteStreamHandler,
        //      [](const Message& message)->void {
        //         std::clog << std::get<Quote>(message).symbol << '\n';
        //         std::clog << "Successfully recieved message from marketData client" << '\n';
        //         std::clog << '\n';
        // });

        while (!stopToken.stop_requested()) {
            const int result = poll(
                listeningSockets, // Array of sockets we're monitoring
                2, //Number of sockets
                500); // Wait up to 500 milliseconds

            if (result == 0) {
                // Timeout expired
                // Return to beginning of the loop and see if a
                // stop was requested
                continue;
            }

            if (result == -1) {
                throwSocketError("Connection failure");
            }

            if (listeningSockets[MARKET_DATA_SOCKET_INT].revents & POLLIN) {

            }

            // if (listeningSockets[ORDER_ENTRY_SOCKET_INT].revents & POLLIN) {
            //
            // }
        }
    }

public:
    void run(std::stop_token stopToken) {
        // Sockets responsible for establishing connections
        Socket marketDataListenerSocket = createListeningSocket(marketDataListenerHost, marketDataListenerPort);
        Socket orderEntryListenerSocket = createListeningSocket(orderEntryListenerHost, orderEntryListenerPort);

        establishServerClientConnections(marketDataListenerSocket, orderEntryListenerSocket);
        processIncomingMessages(std::move(stopToken));

        // Process incoming quotes and trades

        // TCPByteStream orderEntryByteStream{orderEntrySocket};
        // ByteStreamHandler orderEntryByteStreamHandler(&orderEntryByteStream);
        //
        // std::jthread orderEntryByteStreamThread(
        //     &ByteStreamHandler::start,
        //     &orderEntryByteStreamHandler,
        //     [](const Message& message)->void {
        //         std::clog << std::get<Trade>(message).symbol << '\n';
        //         std::clog << "Successfully recieved message from orderEntry client" << '\n';
        //         std::clog << '\n';
        //     }
        // );
    }
};
#endif //SLIPSTREAM_SERVER_H
