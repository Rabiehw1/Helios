/**
 * @file helios/control.h
 * @brief Private management channel between the Windows tray and host.
 */
#pragma once

#include <boost/asio/ip/address_v4.hpp>
#include "src/globals.h"
#include "src/nvhttp.h"
#include "src/rtsp.h"

namespace helios {
  /**
   * @brief Restrict the native server to one explicit private IPv4 address or local loopback.
   * @param text The configured bind address.
   * @return False for wildcard, external, malformed or IPv6 addresses.
   */
  inline bool private_address(const std::string &text) {
    boost::system::error_code ec;
    const auto address = boost::asio::ip::make_address_v4(text, ec);
    if (ec) {
      return false;
    }
    const auto b = address.to_bytes();
    return text == "127.0.0.1" || b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) ||
           (b[0] == 192 && b[1] == 168);
  }

  /**
   * @brief Execute one local operation. Device names and addresses are display data only.
   * @param request A decoded JSON object from the parent process.
   * @return Response without pairing secrets or certificates.
   */
  inline nlohmann::json execute(const nlohmann::json &request) {
    const auto action = request.at("action").get<std::string>();
    if (action == "status") {
      auto pending = nlohmann::json::array();
      for (const auto &item : nvhttp::get_pending_pairings()) {
        pending.push_back({{"id", item.id}, {"name", item.name}, {"address", item.address}});
      }
      const bool streaming = rtsp_stream::session_count() > 0;
      auto clients = nvhttp::get_all_clients();
      for (auto &client : clients) {
        client["connected"] = streaming && rtsp_stream::connected(nvhttp::get_cert_by_uuid(client.at("uuid").get<std::string>()));
      }
      return {{"ok", true}, {"pending", pending}, {"clients", clients}, {"streaming", streaming}};
    }
    const auto id = request.at("id").get<std::string>();
    if (action == "pair") {
      const auto pin = request.at("pin").get<std::string>();
      if (nvhttp::is_valid_pairing_id(id) && nvhttp::is_valid_pairing_pin(pin)) {
        for (const auto &item : nvhttp::get_pending_pairings()) {
          if (item.id == id) {
            const auto name = nvhttp::is_valid_pairing_name(item.name) ? item.name : "Moonlight";
            return {{"ok", nvhttp::pin(id, pin, name)}};
          }
        }
      }
    } else if (action == "deny") {
      return {{"ok", nvhttp::cancel_pairing(id)}};
    } else if (action == "forget" && !id.empty()) {
      const auto cert = nvhttp::get_cert_by_uuid(id);
      const bool removed = !cert.empty() && nvhttp::unpair_client(id);
      if (removed) {
        rtsp_stream::terminate_sessions_by_cert(cert);
      }
      return {{"ok", removed}};
    }
    return {{"ok", false}};
  }

  /**
   * @brief Handle bounded newline-delimited commands on inherited handles only.
   * @details There is no HTTP management listener. Losing the parent stops the host.
   */
  inline void control_loop() {
    auto shutdown = mail::man->event<bool>(mail::shutdown);
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    std::string line;
    while (!shutdown->peek()) {
      DWORD available = 0;
      if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) {
        break;
      }
      if (!available) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        continue;
      }
      char buffer[1024];
      DWORD used = 0;
      if (!ReadFile(input, buffer, (std::min)(available, DWORD(sizeof(buffer))), &used, nullptr) || !used) {
        break;
      }
      line.append(buffer, used);
      size_t end = 0;
      while ((end = line.find('\n')) != std::string::npos) {
        const auto msg = nlohmann::json::parse(line.begin(), line.begin() + end, nullptr, false);
        line.erase(0, end + 1);
        nlohmann::json reply = {{"ok", false}};
        try {
          if (msg.is_object() && msg.value("action", "") == "stop") {
            shutdown->raise(true);
            return;
          }
          reply = execute(msg);
        } catch (const nlohmann::json::exception &) {
          // Discard malformed requests. Never log their contents.
        }
        const auto data = "\n@helios " + reply.dump(-1, ' ', true, nlohmann::json::error_handler_t::replace) + "\n";
        if (std::fwrite(data.data(), 1, data.size(), stdout) != data.size() || std::fflush(stdout)) {
          shutdown->raise(true);
          return;
        }
      }
      if (line.size() > 4096) {
        break;
      }
    }
    shutdown->raise(true);
  }
}  // namespace helios
