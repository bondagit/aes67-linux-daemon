//  daemon_test.cpp
//
//  Copyright (c) 2019 2024 Andrea Bondavalli. All rights reserved.
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.
//

#define CPPHTTPLIB_PAYLOAD_MAX_LENGTH 4096  // max for SDP file
#define BOOST_BIND_GLOBAL_PLACEHOLDERS

#include <httplib.h>
#include <boost/foreach.hpp>
#include <boost/asio.hpp>
#if BOOST_VERSION < 108800
#include <boost/process.hpp>
namespace process = boost::process;
#else
#include <boost/process/v1/child.hpp>
#include <boost/process/v1/io.hpp>
#include <boost/process/v1/pipe.hpp>
#include <boost/process/v1/start_dir.hpp>
namespace process = boost::process::v1;
#endif
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <boost/algorithm/string/replace.hpp>

#include <set>
#include <optional>

#include "RTP_stream_defs.h"
#include "RTP_stream_info.h"

#define BOOST_TEST_MODULE DaemonTest
#include <boost/test/included/unit_test.hpp>

#if !(defined(__arm__) || defined(__arm64__))
// #define _MEMORY_CHECK_
#endif

constexpr static const char g_daemon_address[] = "127.0.0.1";
constexpr static uint16_t g_daemon_port = 9999;
constexpr static uint16_t g_nmos_node_port = 3418;
constexpr static const char g_sap_address[] = "224.2.127.254";
constexpr static uint16_t g_sap_port = 9875;
constexpr static uint16_t g_udp_size = 1024;
constexpr static uint16_t g_sap_header_len = 24;
constexpr static uint16_t g_source_num_max = MAX_SOURCE_STREAMS;
constexpr static uint16_t g_sink_num_max = MAX_SINK_STREAMS;
constexpr static uint16_t g_channels_num_max = MAX_CHANNELS_BY_RTP_STREAM;

using namespace process;
using namespace boost::asio::ip;
using namespace boost::asio;

struct DaemonInstance {
  DaemonInstance() {
    BOOST_TEST_MESSAGE("Starting up test daemon instance ...");
    int retry = 10;
    while (retry-- && daemon_.running()) {
      BOOST_TEST_MESSAGE("Checking daemon instance ...");
      httplib::Client cli(g_daemon_address, g_daemon_port);
      auto res = cli.Get("/");
      if (res) {
        break;
      }
      std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    BOOST_REQUIRE(daemon_.running());
    ok = true;
  }

  ~DaemonInstance() {
    BOOST_TEST_MESSAGE("Tearing down test daemon instance...");
    auto pid = daemon_.native_handle();
    /* trigger normal daemon termination */
    kill(pid, SIGTERM);
    std::error_code ec;
    daemon_.wait(ec);
    BOOST_REQUIRE_MESSAGE(!daemon_.exit_code(), "daemon exited normally");
    ok = false;
  }

  static bool is_ok() { return ok; }

 private:
  child daemon_{
#if defined _MEMORY_CHECK_
      search_path("valgrind"),
#endif
      "../aes67-daemon",       "-c", "daemon.conf", "-p", "9999"};
  inline static bool ok{false};
};

BOOST_TEST_GLOBAL_FIXTURE(DaemonInstance);

struct Client {
  Client() {
    socket_.open(listen_endpoint_.protocol());
    socket_.set_option(udp::socket::reuse_address(true));
    socket_.bind(listen_endpoint_);
    socket_.set_option(
#if BOOST_VERSION < 108700
        multicast::join_group(address::from_string(g_sap_address).to_v4(),
                              address::from_string(g_daemon_address).to_v4())
#else
        multicast::join_group(make_address(g_sap_address).to_v4(),
                              make_address(g_daemon_address).to_v4())
#endif
    );
    cli_.set_connection_timeout(30);
    cli_.set_read_timeout(30);
    cli_.set_write_timeout(30);

    nmos_cli_.set_connection_timeout(30);
    nmos_cli_.set_read_timeout(30);
    nmos_cli_.set_write_timeout(30);
  }

  bool is_alive() {
    auto res = cli_.Get("/");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  std::pair<bool, std::string> get_config() {
    auto res = cli_.Get("/api/config");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  bool set_ptp_config(int domain, int dscp) {
    std::ostringstream os;
    os << "{ \"domain\": " << domain << ", \"dscp\": " << dscp << " }";
    auto res = cli_.Post("/api/ptp/config", os.str(), "application/json");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  std::pair<bool, std::string> get_ptp_status() {
    auto res = cli_.Get("/api/ptp/status");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_ptp_config() {
    auto res = cli_.Get("/api/ptp/config");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  bool add_source(int id, int map_size = -1) {
    std::string json = R"(
{
  "enabled": true,
  "name": "ALSA",
  "io": "Audio Device",
  "map": [ 0, 1 ],
  "max_samples_per_packet": 48,
  "codec": "L16",
  "address": "",
  "ttl": 15,
  "payload_type": 98,
  "dscp": 34,
  "refclk_ptp_traceable": false
}
    )";

    if (map_size >= 0) {
      std::string map = "[ ";
      for (int i = 0; i < map_size; ++i) {
        map += std::to_string(i);
        if (i < map_size - 1) {
          map += ", ";
        }
      }
      map += " ]";
      boost::replace_first(json, "[ 0, 1 ]", map);
    }
    boost::replace_first(json, "ALSA", "ALSA " + std::to_string(id));
    std::string url = std::string("/api/source/") + std::to_string(id);
    auto res = cli_.Put(url.c_str(), json, "application/json");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  bool update_source(int id) {
    std::string json = R"(
{
  "enabled": true,
  "name": "ALSA",
  "io": "Audio Device",
  "map": [ 0, 1 ],
  "max_samples_per_packet": 192,
  "codec": "L24",
  "address": "",
  "ttl": 15,
  "payload_type": 98,
  "dscp": 34,
  "refclk_ptp_traceable": false
}
    )";

    boost::replace_first(json, "ALSA", "ALSA " + std::to_string(id));
    std::string url = std::string("/api/source/") + std::to_string(id);
    auto res = cli_.Put(url.c_str(), json, "application/json");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  std::pair<bool, std::string> get_source_sdp(int id) {
    std::string url = std::string("/api/source/sdp/") + std::to_string(id);
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_sink_status(int id) {
    std::string url = std::string("/api/sink/status/") + std::to_string(id);
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_streams() {
    std::string url = std::string("/api/streams");
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_sources() {
    std::string url = std::string("/api/sources");
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_sinks() {
    std::string url = std::string("/api/sinks");
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  bool remove_source(int id) {
    std::string url = std::string("/api/source/") + std::to_string(id);
    auto res = cli_.Delete(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  bool add_sink_sdp(int id) {
    std::string json = R"(
{
  "name": "ALSA",
  "io": "Audio Device",
  "source": "",
  "use_sdp": true,
  "sdp": "v=0\no=- 1 0 IN IP4 10.0.0.12\ns=ALSA (on ubuntu)_1\nc=IN IP4 239.2.0.12/15\nt=0 0\na=clock-domain:PTPv2 0\nm=audio 6004 RTP/AVP 98\nc=IN IP4 239.2.0.12/15\na=rtpmap:98 L16/44100/2\na=sync-time:0\na=framecount:64-192\na=ptime:1.088435374150\na=maxptime:1.088435374150\na=mediaclk:direct=0\na=ts-refclk:ptp=IEEE1588-2008:00-0C-29-FF-FE-0E-90-C8:0\na=recvonly",
  "delay": 1024,
  "ignore_refclk_gmid": true,
  "map": [ 0, 1 ]
}
  )";

    boost::replace_first(json, "ALSA", "ALSA " + std::to_string(id));
    std::string url = std::string("/api/sink/") + std::to_string(id);
    auto res = cli_.Put(url.c_str(), json, "application/json");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  bool add_sink_custom_sdp(int id, const std::string& sdp) {
    std::string json = R"(
{
  "name": "ALSA",
  "io": "Audio Device",
  "source": "",
  "use_sdp": true,
  "sdp": "SDP",
  "delay": 1024,
  "ignore_refclk_gmid": true,
  "map": [ 0 ]
}
  )";

    boost::replace_first(json, "SDP",
                         boost::replace_all_copy(sdp, "\n", "\\n"));
    boost::replace_first(json, "ALSA", "ALSA " + std::to_string(id));
    std::string url = std::string("/api/sink/") + std::to_string(id);
    auto res = cli_.Put(url.c_str(), json, "application/json");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  bool add_sink_url(int id) {
    std::string json1 = R"(
{
  "io": "Audio Device",
  "use_sdp": false,
  "sdp": "",
  "delay": 1024,
  "ignore_refclk_gmid": true,
  "map": [ 0, 1 ],
  )";

    std::string json =
        json1 +
        std::string("\"name\": \"ALSA " + std::to_string(id) + "\",\n") +
        std::string("\"source\": \"http://") + g_daemon_address + ":" +
        std::to_string(g_daemon_port) + std::string("/api/source/sdp/") +
        std::to_string(id) + "\"\n}";
    std::string url = std::string("/api/sink/") + std::to_string(id);
    auto res = cli_.Put(url.c_str(), json, "application/json");
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  bool remove_sink(int id) {
    std::string url = std::string("/api/sink/") + std::to_string(id);
    auto res = cli_.Delete(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return (res->status == 200);
  }

  bool sap_wait_announcement(int id, const std::string& sdp, int count = 1) {
    char data[g_udp_size];
    while (count-- > 0) {
      BOOST_TEST_MESSAGE("waiting announcement for source " +
                         std::to_string(id));
      std::string sap_sdp;
      do {
        auto len = socket_.receive(boost::asio::buffer(data, g_udp_size));
        if (len <= g_sap_header_len) {
          continue;
        }
        sap_sdp.assign(data + g_sap_header_len, data + len);
      } while (data[0] != 0x20 || sap_sdp != sdp);
      BOOST_CHECK_MESSAGE(true, "SAP announcement SDP and source SDP match");
    }
    return true;
  }

  void sap_wait_all_deletions() {
    char data[g_udp_size];
    std::set<uint8_t> ids;
    while (ids.size() < g_source_num_max) {
      auto len = socket_.receive(boost::asio::buffer(data, g_udp_size));
      if (len <= g_sap_header_len) {
        continue;
      }
      std::string sap_sdp_(data + g_sap_header_len, data + len);
      if (data[0] == 0x24 && sap_sdp_.length() > 3) {
        // o=- 56 0 IN IP4 127.0.0.1
        ids.insert(std::atoi(sap_sdp_.c_str() + 3));
        BOOST_TEST_MESSAGE("waiting deletion for " +
                           std::to_string(g_source_num_max - ids.size()) +
                           " sources");
      }
    }
  }

  bool sap_wait_deletion(int id, const std::string& sdp, int count = 1) {
    char data[g_udp_size];
    while (count-- > 0) {
      BOOST_TEST_MESSAGE("waiting deletion for source " + std::to_string(id));
      std::string sap_sdp;
      do {
        auto len = socket_.receive(boost::asio::buffer(data, g_udp_size));
        if (len <= g_sap_header_len) {
          continue;
        }
        sap_sdp.assign(data + g_sap_header_len, data + len);
      } while (data[0] != 0x24 || sdp.find(sap_sdp) == std::string::npos);
      BOOST_CHECK_MESSAGE(true, "SAP deletion SDP matches");
    }
    return true;
  }

  std::pair<bool, std::string> get_remote_sap_sources() {
    std::string url = std::string("/api/browse/sources/sap");
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_remote_mdns_sources() {
    std::string url = std::string("/api/browse/sources/mdns");
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  std::pair<bool, std::string> get_remote_nmos_sources() {
    std::string url = std::string("/api/browse/sources/nmos");
    auto res = cli_.Get(url.c_str());
    BOOST_REQUIRE_MESSAGE(res != nullptr, "server returned response");
    return {res->status == 200, res->body};
  }

  bool wait_for_remote_mdns_sources(unsigned int num) {
    boost::property_tree::ptree pt;
    int retry = 20;
    do {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      auto json = get_remote_mdns_sources();
      BOOST_REQUIRE_MESSAGE(json.first, "got remote mdns sources");
      std::stringstream ss(json.second);
      boost::property_tree::read_json(ss, pt);
      // BOOST_TEST_MESSAGE(std::to_string(pt.get_child("remote_sources").size()));
    } while (pt.get_child("remote_sources").size() != num && retry--);
    return (retry > 0);
  }

  auto nmos_get(const char* path, int expected_status = 200) {
    std::optional<httplib::Result> res;
    for (int retry = 10; retry-- && !res;) {
      auto result = nmos_cli_.Get(path);
      if (result)
        res.emplace(std::move(result));
      else
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    BOOST_REQUIRE_MESSAGE(res.has_value(),
                          std::string("NMOS request returned no response: ") + path);
    BOOST_REQUIRE_MESSAGE(res->value().status == expected_status,
                std::string("Unexpected NMOS response: ") + path);
    return res->value().body;
  };

  auto nmos_get_response(const char* path) {
    return nmos_cli_.Get(path);
  };

  auto nmos_options(const char* path) {
    return nmos_cli_.Options(path);
  };

  auto nmos_put(const char* path, const std::string& body) {
    return nmos_cli_.Put(path, body, "application/json");
  };

 private:
  httplib::Client cli_{g_daemon_address, g_daemon_port};
  httplib::Client nmos_cli_{g_daemon_address, g_nmos_node_port};
#if BOOST_VERSION < 108700
  io_service io_service_;
#else
  io_context io_service_;
#endif
  udp::socket socket_{io_service_};
  udp::endpoint listen_endpoint_{
#if BOOST_VERSION < 108700
      udp::endpoint(address::from_string("0.0.0.0"), g_sap_port)};
#else
      udp::endpoint(make_address("0.0.0.0"), g_sap_port)};
#endif
};

BOOST_AUTO_TEST_CASE(is_alive) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.is_alive(), "server is alive");
}

BOOST_AUTO_TEST_CASE(get_config) {
  Client cli;
  auto json = cli.get_config();
  BOOST_REQUIRE_MESSAGE(json.first, "got config");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  auto http_port = pt.get<int>("http_port");
  // auto log_severity = pt.get<int>("log_severity");
  auto playout_delay = pt.get<int>("playout_delay");
  auto tic_frame_size_at_1fs = pt.get<int>("tic_frame_size_at_1fs");
  auto max_tic_frame_size = pt.get<int>("max_tic_frame_size");
  auto sample_rate = pt.get<int>("sample_rate");
  auto rtp_mcast_base = pt.get<std::string>("rtp_mcast_base");
  auto rtp_mcast_base_sec = pt.get<std::string>("rtp_mcast_base_sec");
  auto rtp_port = pt.get<int>("rtp_port");
  auto rtp_port_sec = pt.get<int>("rtp_port_sec");
  auto ptp_domain = pt.get<int>("ptp_domain");
  auto ptp_dscp = pt.get<int>("ptp_dscp");
  auto sap_interval = pt.get<int>("sap_interval");
  auto syslog_proto = pt.get<std::string>("syslog_proto");
  auto syslog_server = pt.get<std::string>("syslog_server");
  auto status_file = pt.get<std::string>("status_file");
  auto ptp_status_script = pt.get<std::string>("ptp_status_script");
  auto custom_node_id = pt.get<std::string>("custom_node_id");
  auto node_id = pt.get<std::string>("node_id");
  auto interface_name = pt.get<std::string>("interface_name");
  auto mac_addr = pt.get<std::string>("mac_addr");
  auto ip_addr = pt.get<std::string>("ip_addr");
  auto auto_sinks_update = pt.get<bool>("auto_sinks_update");
  auto mdns_enabled = pt.get<bool>("mdns_enabled");
  auto streamer_enabled = pt.get<bool>("streamer_enabled");
  auto streamer_channels = pt.get<int>("streamer_channels");
  auto streamer_files_num = pt.get<int>("streamer_files_num");
  auto streamer_file_duration = pt.get<int>("streamer_file_duration");
  auto streamer_player_buffer_files_num =
      pt.get<int>("streamer_player_buffer_files_num");
  auto nmos_enabled = pt.get<bool>("nmos_enabled");
  auto nmos_registry_address = pt.get<std::string>("nmos_registry_address");
  auto nmos_registry_port = pt.get<int>("nmos_registry_port");
  auto nmos_query_address = pt.get<std::string>("nmos_query_address");
  auto nmos_query_port = pt.get<int>("nmos_query_port");
  auto nmos_node_port = pt.get<int>("nmos_node_port");
  auto nmos_interface_name =
      pt.get<std::string>("nmos_interface_name");
  auto nmos_label = pt.get<std::string>("nmos_label");
  BOOST_CHECK_MESSAGE(http_port == 9999, "config as excepcted");
  // BOOST_CHECK_MESSAGE(log_severity == 5, "config as excepcted");
  BOOST_CHECK_MESSAGE(playout_delay == 0, "config as excepcted");
  BOOST_CHECK_MESSAGE(tic_frame_size_at_1fs == 192, "config as excepcted");
  BOOST_CHECK_MESSAGE(max_tic_frame_size == 1024, "config as excepcted");
  BOOST_CHECK_MESSAGE(sample_rate == 44100, "config as excepcted");
  BOOST_CHECK_MESSAGE(rtp_mcast_base == "239.1.0.1", "config as excepcted");
  BOOST_CHECK_MESSAGE(rtp_mcast_base_sec == "239.1.1.1", "config as excepcted");
  BOOST_CHECK_MESSAGE(rtp_port == 6004, "config as excepcted");
  BOOST_CHECK_MESSAGE(rtp_port_sec == 6006, "config as excepcted");
  BOOST_CHECK_MESSAGE(ptp_domain == 0, "config as excepcted");
  BOOST_CHECK_MESSAGE(ptp_dscp == 46, "config as excepcted");
  BOOST_CHECK_MESSAGE(sap_interval == 1, "config as excepcted");
  BOOST_CHECK_MESSAGE(syslog_proto == "none", "config as excepcted");
  BOOST_CHECK_MESSAGE(syslog_server == "255.255.255.254:1234",
                      "config as excepcted");
  BOOST_CHECK_MESSAGE(status_file == "", "config as excepcted");
  BOOST_CHECK_MESSAGE(interface_name == "lo", "config as excepcted");
  BOOST_CHECK_MESSAGE(mac_addr == "00:00:00:00:00:00", "config as excepcted");
  BOOST_CHECK_MESSAGE(ip_addr == "127.0.0.1", "config as excepcted");
  BOOST_CHECK_MESSAGE(ptp_status_script == "", "config as excepcted");
  BOOST_CHECK_MESSAGE(node_id == "test node", "config as excepcted");
  BOOST_CHECK_MESSAGE(custom_node_id == "test node", "config as excepcted");
  BOOST_CHECK_MESSAGE(auto_sinks_update == true, "config as excepcted");
#ifdef _USE_AVAHI_
  BOOST_CHECK_MESSAGE(mdns_enabled == true, "config as excepcted");
#else
  BOOST_CHECK_MESSAGE(mdns_enabled == false, "config as excepcted");
#endif
  BOOST_CHECK_MESSAGE(streamer_enabled == false, "config as excepcted");
  BOOST_CHECK_MESSAGE(streamer_channels == 8, "config as excepcted");
  BOOST_CHECK_MESSAGE(streamer_files_num == 6, "config as excepcted");
  BOOST_CHECK_MESSAGE(streamer_file_duration == 3, "config as excepcted");
  BOOST_CHECK_MESSAGE(streamer_player_buffer_files_num == 2,
                      "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_enabled == true, "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_registry_address == "127.0.0.2",
                      "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_registry_port == 3410, "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_query_address == "127.0.0.3", "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_query_port == 3411, "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_node_port == 3418, "config as excepcted");
  BOOST_CHECK_MESSAGE(nmos_interface_name == "lo",
                      "NMOS interface defaults to first interface");
  BOOST_CHECK_MESSAGE(nmos_label == "AES67 Daemon test", "config as excepcted");
}


BOOST_AUTO_TEST_CASE(nmos_node_api) {
  Client cli;
  BOOST_CHECK_EQUAL(cli.nmos_get("/x-nmos/"),
                    "[\"node/\", \"connection/\"]");
  BOOST_CHECK_EQUAL(cli.nmos_get("/x-nmos/connection/"), "[\"v1.1/\"]");
  BOOST_CHECK_EQUAL(cli.nmos_get("/x-nmos/node/"), "[\"v1.3/\"]");

  auto versions = cli.nmos_get("/x-nmos/node/v1.3/");
  boost::property_tree::ptree pt;
  std::stringstream ss(versions);
  boost::property_tree::read_json(ss, pt);
  BOOST_CHECK_EQUAL(pt.size(), 6);

  auto self = cli.nmos_get("/x-nmos/node/v1.3/self");
  pt.clear();
  ss.clear();
  ss.str(self);
  boost::property_tree::read_json(ss, pt);
  BOOST_CHECK(!pt.get<std::string>("id").empty());
  BOOST_CHECK(!pt.get<std::string>("version").empty());
  BOOST_CHECK_EQUAL(pt.get<std::string>("label"), "test node");
  BOOST_CHECK_EQUAL(pt.get<std::string>("description"),
                    "AES67 Linux Daemon");
  BOOST_CHECK_EQUAL(pt.get<std::string>("href"),
                    "http://127.0.0.1:3418/");
  BOOST_CHECK(!pt.get<std::string>("hostname").empty());
  BOOST_REQUIRE_EQUAL(pt.get_child("api.versions").size(), 1);
  BOOST_CHECK_EQUAL(pt.get_child("api.versions").front().second.data(),
                    "v1.3");
  const auto& endpoint = pt.get_child("api.endpoints").front().second;
  BOOST_CHECK_EQUAL(endpoint.get<int>("port"), g_nmos_node_port);
  BOOST_CHECK_EQUAL(endpoint.get<std::string>("protocol"), "http");
  BOOST_CHECK_EQUAL(endpoint.get<bool>("authorization"), false);
  BOOST_REQUIRE_EQUAL(pt.get_child("services").size(), 0);
  BOOST_REQUIRE_EQUAL(pt.get_child("caps").size(), 0);
  BOOST_REQUIRE_EQUAL(pt.get_child("clocks").size(), 1);
  const auto& clock = pt.get_child("clocks").front().second;
  BOOST_CHECK_EQUAL(clock.get<std::string>("name"), "clk0");
  BOOST_CHECK_EQUAL(clock.get<std::string>("ref_type"), "ptp");
  BOOST_CHECK_EQUAL(clock.get<bool>("traceable"), false);
  BOOST_CHECK_EQUAL(clock.get<std::string>("version"), "IEEE1588-2008");
  BOOST_CHECK(!clock.get<std::string>("gmid").empty());
  BOOST_REQUIRE_EQUAL(pt.get_child("interfaces").size(), 1);
  const auto& interface = pt.get_child("interfaces").front().second;
  BOOST_CHECK(!interface.get<std::string>("name").empty());
  BOOST_CHECK(!interface.get<std::string>("port_id").empty());
  BOOST_CHECK(!interface.get<std::string>("chassis_id").empty());

  const std::vector<std::string> resource_paths = {
      "/x-nmos/node/v1.3/devices/", "/x-nmos/node/v1.3/sources/",
      "/x-nmos/node/v1.3/flows/", "/x-nmos/node/v1.3/senders/",
      "/x-nmos/node/v1.3/receivers/"};
  for (const auto& path : resource_paths) {
    auto resources = cli.nmos_get(path.c_str());
    pt.clear();
    ss.clear();
    ss.str(resources);
    boost::property_tree::read_json(ss, pt);
    if (path == "/x-nmos/node/v1.3/devices/") {
      BOOST_CHECK_EQUAL(pt.size(), 1);
      const auto& device = pt.front().second;
      BOOST_CHECK_EQUAL(device.get<std::string>("id").empty(), false);
      BOOST_CHECK_EQUAL(device.get<std::string>("version").empty(), false);
      BOOST_CHECK_EQUAL(device.get<std::string>("label").empty(), false);
      BOOST_CHECK_EQUAL(device.get<std::string>("type"),
                        "urn:x-nmos:device:generic");
      BOOST_CHECK_EQUAL(device.get<std::string>("node_id").empty(), false);
      BOOST_REQUIRE_EQUAL(device.get_child("senders").size(), 0);
      BOOST_REQUIRE_EQUAL(device.get_child("receivers").size(), 0);
      BOOST_TEST_REQUIRE(device.get_child("controls").size() >= 1);
      const auto device_id = device.get<std::string>("id");

      auto device_resource = cli.nmos_get(
          (std::string("/x-nmos/node/v1.3/devices/") + device_id).c_str());
      pt.clear();
      ss.clear();
      ss.str(device_resource);
      boost::property_tree::read_json(ss, pt);
      BOOST_CHECK_EQUAL(pt.get<std::string>("id"), device_id);
    } else {
      BOOST_CHECK(pt.empty());
    }
  }

  Client daemon_cli;
  BOOST_REQUIRE_MESSAGE(daemon_cli.add_source(0), "added source 0 for NMOS");
  BOOST_REQUIRE_MESSAGE(daemon_cli.add_sink_sdp(0), "added sink 0 for NMOS");

  boost::property_tree::ptree sources_pt;
  bool source_registered = false;
  for (int retry = 10; retry-- && !source_registered;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto sources = cli.nmos_get("/x-nmos/node/v1.3/sources/");
    sources_pt.clear();
    ss.clear();
    ss.str(sources);
    boost::property_tree::read_json(ss, sources_pt);
    source_registered = sources_pt.size() == 1;
  }
  BOOST_REQUIRE_MESSAGE(source_registered, "source registered in NMOS Node API");
  const auto source_id = sources_pt.front().second.get<std::string>("id");
  BOOST_CHECK_EQUAL(sources_pt.front().second.get<std::string>("format"),
                    "urn:x-nmos:format:audio");

  auto source = cli.nmos_get((std::string("/x-nmos/node/v1.3/sources/") + source_id).c_str());
  pt.clear();
  ss.clear();
  ss.str(source);
  boost::property_tree::read_json(ss, pt);
  BOOST_CHECK_EQUAL(pt.get<std::string>("id"), source_id);
  BOOST_CHECK_EQUAL(pt.get<std::string>("device_id").empty(), false);

  bool flow_registered = false;
  for (int retry = 10; retry-- && !flow_registered;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto flows = cli.nmos_get("/x-nmos/node/v1.3/flows/");
    pt.clear();
    ss.clear();
    ss.str(flows);
    boost::property_tree::read_json(ss, pt);
    flow_registered = pt.size() == 1;
  }
  BOOST_REQUIRE_MESSAGE(flow_registered, "flow registered in NMOS Node API");
  const auto& flow = pt.front().second;
  BOOST_CHECK_EQUAL(flow.get<std::string>("id").empty(), false);
  BOOST_CHECK_EQUAL(flow.get<std::string>("version").empty(), false);
  BOOST_CHECK_EQUAL(flow.get<std::string>("label").empty(), false);
  BOOST_CHECK_EQUAL(flow.get<std::string>("source_id"), source_id);
  BOOST_CHECK_EQUAL(flow.get<std::string>("device_id").empty(), false);
  BOOST_CHECK_EQUAL(flow.get<std::string>("format"),
                    "urn:x-nmos:format:audio");
  BOOST_CHECK_EQUAL(flow.get<std::string>("media_type"), "audio/L16");
  BOOST_CHECK_EQUAL(flow.get<int>("grain_rate.numerator"), 44100);
  BOOST_CHECK_EQUAL(flow.get<int>("grain_rate.denominator"), 48);
  BOOST_CHECK_EQUAL(flow.get<int>("sample_rate.numerator"), 44100);
  BOOST_CHECK_EQUAL(flow.get<int>("sample_rate.denominator"), 1);
  BOOST_CHECK_EQUAL(flow.get<int>("bit_depth"), 16);
  BOOST_REQUIRE_EQUAL(flow.get_child("channels").size(), 2);
  const auto flow_id = flow.get<std::string>("id");

  auto flow_resource = cli.nmos_get(
      (std::string("/x-nmos/node/v1.3/flows/") + flow_id).c_str());
  pt.clear();
  ss.clear();
  ss.str(flow_resource);
  boost::property_tree::read_json(ss, pt);
  BOOST_CHECK_EQUAL(pt.get<std::string>("id"), flow_id);

  auto senders = cli.nmos_get("/x-nmos/node/v1.3/senders/");
  pt.clear();
  ss.clear();
  ss.str(senders);
  boost::property_tree::read_json(ss, pt);
  BOOST_REQUIRE_EQUAL(pt.size(), 1);
  const auto& sender = pt.front().second;
  BOOST_CHECK_EQUAL(sender.get<std::string>("id").empty(), false);
  BOOST_CHECK_EQUAL(sender.get<std::string>("version").empty(), false);
  BOOST_CHECK_EQUAL(sender.get<std::string>("label").empty(), false);
  BOOST_CHECK_EQUAL(sender.get<std::string>("flow_id").empty(), false);
  BOOST_CHECK_EQUAL(sender.get<std::string>("flow_id"),
                    flow_id);
  const auto sender_id = sender.get<std::string>("id");
  BOOST_CHECK_EQUAL(sender.get<std::string>("transport"),
                    "urn:x-nmos:transport:rtp.mcast");
  BOOST_CHECK_EQUAL(sender.get<std::string>("device_id").empty(), false);
  BOOST_CHECK_EQUAL(sender.get<std::string>("manifest_href").empty(), false);
  BOOST_CHECK(sender.get_child("interface_bindings").size() >= 1);
  BOOST_CHECK_EQUAL(sender.get<bool>("subscription.active"), true);

  auto sender_resource = cli.nmos_get(
      (std::string("/x-nmos/node/v1.3/senders/") + sender_id).c_str());
  pt.clear();
  ss.clear();
  ss.str(sender_resource);
  boost::property_tree::read_json(ss, pt);
  BOOST_CHECK_EQUAL(pt.get<std::string>("id"), sender_id);

  bool receiver_registered = false;
  for (int retry = 10; retry-- && !receiver_registered;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto receivers = cli.nmos_get("/x-nmos/node/v1.3/receivers/");
    pt.clear();
    ss.clear();
    ss.str(receivers);
    boost::property_tree::read_json(ss, pt);
    receiver_registered = pt.size() == 1;
  }
  BOOST_REQUIRE_MESSAGE(receiver_registered, "sink registered in NMOS Node API");
  const auto& receiver = pt.front().second;
  BOOST_CHECK_EQUAL(receiver.get<std::string>("id").empty(), false);
  BOOST_CHECK_EQUAL(receiver.get<std::string>("version").empty(), false);
  BOOST_CHECK_EQUAL(receiver.get<std::string>("label").empty(), false);
  BOOST_CHECK_EQUAL(receiver.get<std::string>("device_id").empty(), false);
  BOOST_CHECK_EQUAL(receiver.get<std::string>("transport"),
                    "urn:x-nmos:transport:rtp.mcast");
  BOOST_CHECK(receiver.get_child("interface_bindings").size() >= 1);
  BOOST_CHECK_EQUAL(receiver.get<std::string>("format"),
                    "urn:x-nmos:format:audio");
  BOOST_REQUIRE_EQUAL(receiver.get_child("caps.media_types").size(), 2);
  BOOST_CHECK(receiver.get_child_optional("subscription.sender_id"));
  BOOST_CHECK_EQUAL(receiver.get<bool>("subscription.active"), false);
  const auto receiver_id = receiver.get<std::string>("id");

  auto receiver_resource = cli.nmos_get(
      (std::string("/x-nmos/node/v1.3/receivers/") + receiver_id).c_str());
  pt.clear();
  ss.clear();
  ss.str(receiver_resource);
  boost::property_tree::read_json(ss, pt);
  BOOST_CHECK_EQUAL(pt.get<std::string>("id"), receiver_id);

  const auto receiver_target_path =
      std::string("/x-nmos/node/v1.3/receivers/") + receiver_id + "/target";
  auto preflight = cli.nmos_options(receiver_target_path.c_str());
  BOOST_REQUIRE_MESSAGE(preflight, "receiver target preflight responded");
  BOOST_CHECK_EQUAL(preflight->status, 200);
  BOOST_CHECK_NE(preflight->get_header_value("Access-Control-Allow-Methods")
                     .find("PUT"),
                 std::string::npos);

  auto target_put = cli.nmos_put(receiver_target_path.c_str(), "{}");
  BOOST_REQUIRE_MESSAGE(target_put, "receiver target PUT responded");
  BOOST_CHECK_EQUAL(target_put->status, 501);

  cli.nmos_get("/x-nmos/node/v1.3/sources/00000000-0000-0000-0000-000000000000", 404);
  cli.nmos_get("/x-nmos/node/v1.3/receivers/00000000-0000-0000-0000-000000000000", 404);
  cli.nmos_get("/x-nmos/node/v1.3/senders/00000000-0000-0000-0000-000000000000", 404);
  cli.nmos_get("/x-nmos/node/v1.3/flows/00000000-0000-0000-0000-000000000000", 404);
  cli.nmos_get("/x-nmos/node/v1.3/devices/00000000-0000-0000-0000-000000000000", 404);

  auto invalid_path =
      cli.nmos_get_response("/x-nmos/node/v1.3/00000000-0000-0000-0000-000000000000");
  BOOST_REQUIRE_MESSAGE(invalid_path, "invalid NMOS path returned a response");
  BOOST_CHECK_EQUAL(invalid_path->status, 404);
  BOOST_CHECK_EQUAL(invalid_path->get_header_value("Content-Type"),
                    "application/json");

  BOOST_REQUIRE_MESSAGE(daemon_cli.remove_source(0), "removed source 0 after NMOS test");
  BOOST_REQUIRE_MESSAGE(daemon_cli.remove_sink(0), "removed sink 0 after NMOS test");

  for (const auto& path : resource_paths) {
    auto resources = cli.nmos_get(path.c_str());
    pt.clear();
    ss.clear();
    ss.str(resources);
    boost::property_tree::read_json(ss, pt);
    if (path == "/x-nmos/node/v1.3/devices/")
      BOOST_CHECK_EQUAL(pt.size(), 1);
    else
      BOOST_CHECK(pt.empty());
  }
}

BOOST_AUTO_TEST_CASE(get_ptp_status) {
  Client cli;
  auto json = cli.get_ptp_status();
  BOOST_REQUIRE_MESSAGE(json.first, "got ptp status");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  auto status = pt.get<std::string>("status");
  auto jitter = pt.get<int>("jitter");
  BOOST_REQUIRE_MESSAGE(status == "unlocked" && jitter >= 0,
                        "ptp status as excepcted");
}

BOOST_AUTO_TEST_CASE(get_ptp_config) {
  Client cli;
  auto json = cli.get_ptp_config();
  BOOST_REQUIRE_MESSAGE(json.first, "got ptp config");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  auto domain = pt.get<int>("domain");
  auto dscp = pt.get<int>("dscp");
  BOOST_REQUIRE_MESSAGE(domain == 0 && dscp == 46, "ptp config as excepcted");
}

BOOST_AUTO_TEST_CASE(set_ptp_config) {
  Client cli;
  auto res = cli.set_ptp_config(1, 48);
  BOOST_REQUIRE_MESSAGE(res, "set new ptp config");
  auto json = cli.get_ptp_config();
  BOOST_REQUIRE_MESSAGE(json.first, "got new ptp config");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  auto domain = pt.get<int>("domain");
  auto dscp = pt.get<int>("dscp");
  BOOST_REQUIRE_MESSAGE(domain == 1 && dscp == 48, "ptp config as excepcted");
  std::ifstream fs("./daemon.conf");
  BOOST_REQUIRE_MESSAGE(fs.good(), "config file status as excepcted");
  boost::property_tree::read_json(fs, pt);
  domain = pt.get<int>("ptp_domain");
  dscp = pt.get<int>("ptp_dscp");
  BOOST_REQUIRE_MESSAGE(domain == 1 && dscp == 48,
                        "ptp config file as excepcted");
  res = cli.set_ptp_config(0, 46);
  BOOST_REQUIRE_MESSAGE(res, "set default ptp config");
}

BOOST_AUTO_TEST_CASE(add_invalid_source) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(!cli.add_source(g_source_num_max),
                        "not added source " + std::to_string(g_source_num_max));
  BOOST_REQUIRE_MESSAGE(!cli.add_source(-1), "not added source -1");
}

BOOST_AUTO_TEST_CASE(add_invalid_source_map) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(!cli.add_source(0, 0),
                        "not added source " + std::to_string(0));
  BOOST_REQUIRE_MESSAGE(!cli.add_source(0, 0), "not added source 0");
  BOOST_REQUIRE_MESSAGE(!cli.add_source(0, g_channels_num_max + 1),
                        "not added source " + std::to_string(0));
  BOOST_REQUIRE_MESSAGE(!cli.add_source(0, g_channels_num_max + 1), "not added source 0");
}

BOOST_AUTO_TEST_CASE(remove_invalid_source) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(
      !cli.remove_source(g_source_num_max),
      "not removed source " + std::to_string(g_source_num_max));
  BOOST_REQUIRE_MESSAGE(!cli.remove_source(-1), "not removed source -1");
}

BOOST_AUTO_TEST_CASE(add_remove_source) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_source(0), "added source 0");
  BOOST_REQUIRE_MESSAGE(cli.remove_source(0), "removed source 0");
}

BOOST_AUTO_TEST_CASE(add_update_remove_source) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_source(0), "added source 0");
  BOOST_REQUIRE_MESSAGE(cli.update_source(0), "updated source 0");
  BOOST_REQUIRE_MESSAGE(cli.remove_source(0), "removed source 0");
}

BOOST_AUTO_TEST_CASE(add_remove_sink) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(0), "added sink 0");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
}

BOOST_AUTO_TEST_CASE(add_update_remove_sink) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(0), "added sink 0");
  BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(0), "updated sink 0");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
}

BOOST_AUTO_TEST_CASE(add_sink_sdp_rtpmap_channels) {
  Client cli;
  const std::string sdp =
      "v=0\no=- 1 0 IN IP4 10.0.0.12\ns=mono\nt=0 0\n"
      "m=audio 6004 RTP/AVP 98\nc=IN IP4 239.2.0.12/15\n";
  BOOST_REQUIRE_MESSAGE(
      cli.add_sink_custom_sdp(0, sdp + "a=rtpmap:98 L24/48000/1\na=ptime:1\n"),
      "added sink 0 with number of channels");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
  BOOST_REQUIRE_MESSAGE(
      cli.add_sink_custom_sdp(0, sdp + "a=rtpmap:98 L24/48000\na=ptime:1\n"),
      "added sink 0 without number of channels");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
  BOOST_REQUIRE_MESSAGE(
      !cli.add_sink_custom_sdp(0, sdp + "a=rtpmap:98 L24\na=ptime:1\n"),
      "not added sink 0 without sample rate");
}

BOOST_AUTO_TEST_CASE(add_sink_sdp_other_media) {
  Client cli;
  const std::string session = "v=0\no=- 1 0 IN IP4 10.0.0.12\ns=av\nt=0 0\n";
  const std::string audio =
      "m=audio 6004 RTP/AVP 98\nc=IN IP4 239.2.0.12/15\n"
      "a=rtpmap:98 L24/48000/1\na=ptime:1\n";
  /* the connection info of the video is not supported for the audio */
  const std::string video =
      "m=video 6010 RTP/AVP 96\nc=IN IP6 FF15::101\na=rtpmap:96 raw/90000\n";
  BOOST_REQUIRE_MESSAGE(cli.add_sink_custom_sdp(0, session + audio + video),
                        "added sink 0 with audio before video");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
  BOOST_REQUIRE_MESSAGE(cli.add_sink_custom_sdp(0, session + video + audio),
                        "added sink 0 with audio after video");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
  /* the audio media is still checked after the video */
  std::string invalid = audio;
  boost::replace_first(invalid, "IN IP4 239.2.0.12/15", "IN IP6 FF15::101");
  BOOST_REQUIRE_MESSAGE(!cli.add_sink_custom_sdp(0, session + video + invalid),
                        "not added sink 0 with invalid audio after video");
}

BOOST_AUTO_TEST_CASE(source_check_sap) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_source(0), "added source 0");
  auto sdp = cli.get_source_sdp(0);
  BOOST_REQUIRE_MESSAGE(sdp.first, "got source sdp 0");
  cli.sap_wait_announcement(0, sdp.second);
  BOOST_REQUIRE_MESSAGE(cli.remove_source(0), "removed source 0");
  cli.sap_wait_deletion(0, sdp.second, 3);
}

BOOST_AUTO_TEST_CASE(source_check_sap_browser) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_source(0), "added source 0");
  auto sdp = cli.get_source_sdp(0);
  BOOST_REQUIRE_MESSAGE(sdp.first, "got source sdp 0");
  cli.sap_wait_announcement(0, sdp.second);
  auto json = cli.get_remote_sap_sources();
  BOOST_REQUIRE_MESSAGE(json.first, "got remote sap sources");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  BOOST_FOREACH (auto const& v, pt.get_child("remote_sources")) {
    BOOST_REQUIRE_MESSAGE(
        v.second.get<std::string>("sdp") == sdp.second,
        "returned sap source " + v.second.get<std::string>("id"));
  }
  BOOST_REQUIRE_MESSAGE(cli.remove_source(0), "removed source 0");
  cli.sap_wait_deletion(0, sdp.second, 3);
  json = cli.get_remote_sap_sources();
  BOOST_REQUIRE_MESSAGE(json.first, "got remote sap sources");
  std::stringstream ss1(json.second);
  boost::property_tree::read_json(ss1, pt);
  BOOST_REQUIRE_MESSAGE(pt.get_child("remote_sources").size() == 0,
                        "no remote sap sources");
}

BOOST_AUTO_TEST_CASE(source_check_nmos_browser_filter) {
  Client cli;
  const auto json = cli.get_remote_nmos_sources();
  BOOST_REQUIRE_MESSAGE(json.first, "got remote NMOS sources");

  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  BOOST_FOREACH (auto const& source, pt.get_child("remote_sources")) {
    BOOST_CHECK_EQUAL(source.second.get<std::string>("source"), "NMOS");
  }
}

#ifdef _USE_AVAHI_
BOOST_AUTO_TEST_CASE(source_check_mdns_browser) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_source(0), "added source 0");
  auto sdp = cli.get_source_sdp(0);
  BOOST_REQUIRE_MESSAGE(sdp.first, "got source sdp 0");
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(1),
                        "remote mdns source found");
  auto json = cli.get_remote_mdns_sources();
  BOOST_REQUIRE_MESSAGE(json.first, "got remote mdns sources");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  BOOST_FOREACH (auto const& v, pt.get_child("remote_sources")) {
    BOOST_REQUIRE_MESSAGE(
        v.second.get<std::string>("sdp") == sdp.second,
        "returned mdns source " + v.second.get<std::string>("id"));
  }
  BOOST_REQUIRE_MESSAGE(cli.remove_source(0), "removed source 0");
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(0),
                        "no remote mdns sources");
}

BOOST_AUTO_TEST_CASE(source_check_mdns_browser_update) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_source(0), "added source 0");
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(1),
                        "remote mdns source found");
  BOOST_REQUIRE_MESSAGE(cli.update_source(0), "updated source 0");
  auto sdp = cli.get_source_sdp(0);
  BOOST_REQUIRE_MESSAGE(sdp.first, "got source sdp 0");
  int retry = 10;
  bool found = false;
  do {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    auto json = cli.get_remote_mdns_sources();
    BOOST_REQUIRE_MESSAGE(json.first, "got remote mdns sources");
    std::stringstream ss(json.second);
    boost::property_tree::ptree pt;
    boost::property_tree::read_json(ss, pt);
    // BOOST_TEST_MESSAGE(std::to_string(pt.get_child("remote_sources").size()));
    BOOST_FOREACH (auto const& v, pt.get_child("remote_sources")) {
      if (v.second.get<std::string>("sdp") == sdp.second) {
        found = true;
      }
    }
  } while (retry-- && !found);
  BOOST_REQUIRE_MESSAGE(retry > 0, "remote mdns source updated");
  BOOST_REQUIRE_MESSAGE(cli.remove_source(0), "removed source 0");
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(0),
                        "no remote mdns sources");
}
#endif

BOOST_AUTO_TEST_CASE(sink_check_status) {
  Client cli;
  BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(0), "added sink 0");
  auto json = cli.get_sink_status(0);
  BOOST_REQUIRE_MESSAGE(json.first, "got sink status 0");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  // auto is_sink_muted = pt.get<bool>("sink_flags.muted");
  auto is_sink_some_muted = pt.get<bool>("sink_flags.some_muted");
  // auto is_sink_all_muted = pt.get<bool>("sink_flags.all_muted");
  //  BOOST_REQUIRE_MESSAGE(is_sink_muted, "sink is muted");
  // BOOST_REQUIRE_MESSAGE(!is_sink_all_muted, "all sinks are muted");
  BOOST_REQUIRE_MESSAGE(!is_sink_some_muted, "some sinks are muted");
  BOOST_REQUIRE_MESSAGE(cli.remove_sink(0), "removed sink 0");
}

BOOST_AUTO_TEST_CASE(add_remove_all_sources) {
  Client cli;
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_source(id),
                          std::string("added source ") + std::to_string(id));
  }
  auto json = cli.get_sources();
  BOOST_REQUIRE_MESSAGE(json.first, "got sources");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  uint8_t id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sources")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned source " + std::to_string(id));
    ++id;
  }
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_source(id),
                          std::string("removed source ") + std::to_string(id));
  }
}

BOOST_AUTO_TEST_CASE(add_remove_all_sinks) {
  Client cli;
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(id),
                          std::string("added sink ") + std::to_string(id));
  }
  auto json = cli.get_sinks();
  BOOST_REQUIRE_MESSAGE(json.first, "got sinks");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  uint8_t id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sinks")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned sink " + std::to_string(id));
    ++id;
  }
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_sink(id),
                          std::string("removed sink ") + std::to_string(id));
  }
}

BOOST_AUTO_TEST_CASE(add_remove_check_all) {
  Client cli;
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_source(id),
                          std::string("added source ") + std::to_string(id));
  }
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(id),
                          std::string("added sink ") + std::to_string(id));
  }
  auto json = cli.get_streams();
  BOOST_REQUIRE_MESSAGE(json.first, "got streams");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  uint8_t id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sources")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned source " + std::to_string(id));
    ++id;
  }
  id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sinks")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned sink " + std::to_string(id));
    ++id;
  }
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_source(id),
                          std::string("removed source ") + std::to_string(id));
  }
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_sink(id),
                          std::string("removed sink ") + std::to_string(id));
  }
}

BOOST_AUTO_TEST_CASE(add_remove_update_check_all) {
  Client cli;
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_source(id),
                          std::string("added source ") + std::to_string(id));
  }
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.update_source(id),
                          std::string("updated source ") + std::to_string(id));
  }
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(id),
                          std::string("added sink ") + std::to_string(id));
  }
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_sink_url(id),
                          std::string("updated sink ") + std::to_string(id));
  }
  auto json = cli.get_streams();
  BOOST_REQUIRE_MESSAGE(json.first, "got streams");
  boost::property_tree::ptree pt;
  std::stringstream ss(json.second);
  boost::property_tree::read_json(ss, pt);
  uint8_t id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sources")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned source " + std::to_string(id));
    ++id;
  }
  id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sinks")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned sink " + std::to_string(id));
    ++id;
  }
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_source(id),
                          std::string("removed source ") + std::to_string(id));
  }
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_sink(id),
                          std::string("removed sink ") + std::to_string(id));
  }
}

BOOST_AUTO_TEST_CASE(add_remove_check_sap_browser_all) {
  Client cli;
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_source(id),
                          std::string("added source ") + std::to_string(id));
  }
  for (int id = 0; id < g_source_num_max; id++) {
    auto sdp = cli.get_source_sdp(id);
    BOOST_REQUIRE_MESSAGE(sdp.first,
                          std::string("got source sdp ") + std::to_string(id));
    cli.sap_wait_announcement(id, sdp.second);
  }
  boost::property_tree::ptree pt;
  int retry = 10;
  do {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    auto json = cli.get_remote_sap_sources();
    BOOST_REQUIRE_MESSAGE(json.first, "got remote sap sources");
    std::stringstream ss(json.second);
    boost::property_tree::read_json(ss, pt);
    // BOOST_TEST_MESSAGE(std::to_string(pt.get_child("remote_sources").size()));
  } while (pt.get_child("remote_sources").size() != g_source_num_max &&
           retry--);
  BOOST_REQUIRE_MESSAGE(
      pt.get_child("remote_sources").size() == g_source_num_max,
      "found " + std::to_string(pt.get_child("remote_sources").size()) +
          " remote sap sources");
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(id),
                          std::string("added sink ") + std::to_string(id));
  }
  auto json = cli.get_streams();
  BOOST_REQUIRE_MESSAGE(json.first, "got streams");
  std::stringstream ss1(json.second);
  boost::property_tree::read_json(ss1, pt);
  uint8_t id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sources")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned source " + std::to_string(id));
    ++id;
  }
  id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sinks")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned sink " + std::to_string(id));
    ++id;
  }
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_source(id),
                          std::string("removed source ") + std::to_string(id));
  }
  cli.sap_wait_all_deletions();
  retry = 10;
  do {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    auto json = cli.get_remote_sap_sources();
    BOOST_REQUIRE_MESSAGE(json.first, "got remote sap sources");
    std::stringstream ss2(json.second);
    boost::property_tree::read_json(ss2, pt);
    // BOOST_TEST_MESSAGE(std::to_string(pt.get_child("remote_sources").size()));
  } while (pt.get_child("remote_sources").size() > 0 && retry--);
  BOOST_REQUIRE_MESSAGE(pt.get_child("remote_sources").size() == 0,
                        "no remote sap sources");
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_sink(id),
                          std::string("removed sink ") + std::to_string(id));
  }
}

#ifdef _USE_AVAHI_
BOOST_AUTO_TEST_CASE(add_remove_check_mdns_browser_all) {
  Client cli;
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_source(id),
                          std::string("added source ") + std::to_string(id));
  }
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(g_source_num_max),
                        "remote mdns sources found");
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_sink_sdp(id),
                          std::string("added sink ") + std::to_string(id));
  }
  auto json = cli.get_streams();
  BOOST_REQUIRE_MESSAGE(json.first, "got streams");
  std::stringstream ss1(json.second);
  boost::property_tree::ptree pt;
  boost::property_tree::read_json(ss1, pt);
  uint8_t id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sources")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned source " + std::to_string(id));
    ++id;
  }
  id = 0;
  BOOST_FOREACH (auto const& v, pt.get_child("sinks")) {
    BOOST_REQUIRE_MESSAGE(v.second.get<uint8_t>("id") == id,
                          "returned sink " + std::to_string(id));
    ++id;
  }
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_source(id),
                          std::string("removed source ") + std::to_string(id));
  }
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(0),
                        "no remote mdns sources found");
  for (int id = 0; id < g_sink_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_sink(id),
                          std::string("removed sink ") + std::to_string(id));
  }
}

BOOST_AUTO_TEST_CASE(add_remove_check_mdns_browser_update_all) {
  Client cli;
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.add_source(id),
                          std::string("added source ") + std::to_string(id));
  }
  std::vector<std::string> sdps{g_source_num_max};
  for (int id = 0; id < g_source_num_max; id++) {
    auto sdp = cli.get_source_sdp(id);
    BOOST_REQUIRE_MESSAGE(sdp.first, "got source sdp id " + std::to_string(id));
    sdps[id] = sdp.second;
  }
  int retry = 10, found;
  do {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    auto json = cli.get_remote_mdns_sources();
    BOOST_REQUIRE_MESSAGE(json.first, "got remote mdns sources");
    std::stringstream ss(json.second);
    boost::property_tree::ptree pt;
    boost::property_tree::read_json(ss, pt);
    found = 0;
    for (int id = 0; id < g_source_num_max; id++) {
      BOOST_FOREACH (auto const& v, pt.get_child("remote_sources")) {
        if (v.second.get<std::string>("sdp") == sdps[id]) {
          found++;
        }
      }
    }
  } while (retry-- && found < g_source_num_max);
  BOOST_REQUIRE_MESSAGE(retry > 0, "all remote mdns source updated");
  for (int id = 0; id < g_source_num_max; id++) {
    BOOST_REQUIRE_MESSAGE(cli.remove_source(id),
                          std::string("removed source ") + std::to_string(id));
  }
  BOOST_REQUIRE_MESSAGE(cli.wait_for_remote_mdns_sources(0),
                        "no remote mdns sources found");
}
#endif
