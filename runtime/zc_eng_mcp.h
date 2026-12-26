/*
 * zc_eng_mcp.h — ZCEngine In-Process Local HTTP MCP Server (PhasmaEngine-inspired)
 *
 * Strictly ISO C11 + POSIX sockets (or Winsock2 on Windows), ZERO malloc:
 *   - Listens strictly on 127.0.0.1:<port> (never exposes externally)
 *   - Supports GET /health and POST /mcp (JSON-RPC 2.0)
 *   - Methods: initialize, tools/list, tools/call
 *   - Tools: engine_describe_api, engine_doctor, engine_profile,
 *            engine_set_tier, engine_capture, engine_verify_tiers
 */

#ifndef ZC_ENG_MCP_H
#define ZC_ENG_MCP_H

#include "zc_eng_visbuf.h"
#include "zc_eng_vulkan.h"

#if !defined(_WIN32)
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <signal.h>
#  include <sys/socket.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcEngMcpCallbacks {
    void (*write_describe_api)(char *buf, size_t cap);
    void (*write_doctor_json)(char *buf, size_t cap);
    void (*write_profile_json)(char *buf, size_t cap, uint32_t tier);
    void (*write_verify_tiers_json)(char *buf, size_t cap);
    void (*write_capture_json)(char *buf, size_t cap, uint32_t tier);
} ZcEngMcpCallbacks;

static volatile int g_zc_mcp_stop = 0;

#if !defined(_WIN32)
static void zc_mcp_sig_handler(int sig) {
    (void)sig;
    g_zc_mcp_stop = 1;
}

static inline int zc_eng_mcp_send_http(int client_fd, int status_code,
                                       const char *status_text,
                                       const char *content_type,
                                       const char *body) {
    char hdr[512];
    size_t body_len = strlen(body);
    int hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %d %s\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %zu\r\n"
                        "Connection: close\r\n\r\n",
                        status_code, status_text, content_type, body_len);
    if (hlen <= 0 || (size_t)hlen >= sizeof(hdr)) return -1;
    (void)send(client_fd, hdr, (size_t)hlen, 0);
    size_t sent = 0u;
    while (sent < body_len) {
        ssize_t n = send(client_fd, body + sent, body_len - sent, 0);
        if (n <= 0) break;
        sent += (size_t)n;
    }
    return 0;
}

static inline int zc_eng_mcp_extract_id(const char *req, char *out_id, size_t cap) {
    const char *p = strstr(req, "\"id\"");
    if (p == NULL) {
        snprintf(out_id, cap, "1");
        return 0;
    }
    p = strchr(p, ':');
    if (p == NULL) {
        snprintf(out_id, cap, "1");
        return 0;
    }
    p++;
    while (*p == ' ' || *p == '\t') p++;
    size_t i = 0u;
    if (*p == '"') {
        out_id[i++] = *p++;
        while (*p != '\0' && *p != '"' && i + 2u < cap) out_id[i++] = *p++;
        if (*p == '"' && i + 1u < cap) out_id[i++] = '"';
    } else {
        while ((*p >= '0' && *p <= '9') || *p == '-') {
            if (i + 1u >= cap) break;
            out_id[i++] = *p++;
        }
    }
    out_id[i] = '\0';
    if (i == 0u) snprintf(out_id, cap, "1");
    return 0;
}

static inline int zc_eng_mcp_serve(uint16_t port, uint32_t max_requests,
                                   const ZcEngMcpCallbacks *cb) {
    if (cb == NULL) return ZC_ENG_ERR_ARG;
    g_zc_mcp_stop = 0;
    signal(SIGINT, zc_mcp_sig_handler);
    signal(SIGTERM, zc_mcp_sig_handler);

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) return ZC_ENG_ERR_OS;

    int opt = 1;
    (void)setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(srv, 4) != 0) {
        close(srv);
        return ZC_ENG_ERR_OS;
    }

    fprintf(stdout, "{\"event\":\"mcp_ready\",\"url\":\"http://127.0.0.1:%u/mcp\",\"health\":\"http://127.0.0.1:%u/health\"}\n",
            (unsigned)port, (unsigned)port);
    fflush(stdout);

    static char req_buf[8192];
    static char payload_buf[16384];
    static char resp_buf[18432];
    uint32_t current_tier = ZC_TIER_ULTRA;
    uint32_t served = 0u;

    while (!g_zc_mcp_stop && (max_requests == 0u || served < max_requests)) {
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) {
            if (g_zc_mcp_stop) break;
            continue;
        }
        size_t total = 0u;
        size_t need = 0u;
        const char *hdr_end = NULL;
        while (total + 1u < sizeof(req_buf)) {
            ssize_t n = recv(cli, req_buf + total, sizeof(req_buf) - 1u - total, 0);
            if (n <= 0) break;
            total += (size_t)n;
            req_buf[total] = '\0';
            if (hdr_end == NULL) {
                hdr_end = strstr(req_buf, "\r\n\r\n");
                if (hdr_end != NULL) {
                    const char *cl = strstr(req_buf, "Content-Length:");
                    if (cl == NULL) cl = strstr(req_buf, "content-length:");
                    if (cl != NULL && cl < hdr_end) {
                        cl += 15;
                        while (*cl == ' ' || *cl == '\t') cl++;
                        size_t cl_val = 0u;
                        while (*cl >= '0' && *cl <= '9') {
                            cl_val = cl_val * 10u + (size_t)(*cl - '0');
                            cl++;
                        }
                        need = (size_t)((hdr_end + 4) - req_buf) + cl_val;
                    } else {
                        need = total;
                    }
                }
            }
            if (hdr_end != NULL && total >= need) break;
        }
        if (total == 0u) {
            close(cli);
            continue;
        }
        req_buf[total] = '\0';

        if (strncmp(req_buf, "GET /health", 11u) == 0) {
            snprintf(resp_buf, sizeof(resp_buf),
                     "{\"status\":\"ok\",\"engine\":\"ZCEngine\",\"tier\":\"%s\",\"pso_cap\":%u}",
                     zc_eng_tier_name(current_tier), ZC_RG_MAX_PSOS);
            (void)zc_eng_mcp_send_http(cli, 200, "OK", "application/json", resp_buf);
            close(cli);
            served++;
            continue;
        }

        if (strncmp(req_buf, "POST /mcp", 9u) != 0) {
            (void)zc_eng_mcp_send_http(cli, 404, "Not Found", "application/json",
                                       "{\"error\":\"use GET /health or POST /mcp\"}");
            close(cli);
            continue;
        }

        const char *body = strstr(req_buf, "\r\n\r\n");
        body = (body != NULL) ? (body + 4) : req_buf;
        char rpc_id[64];
        zc_eng_mcp_extract_id(body, rpc_id, sizeof(rpc_id));

        if (strstr(body, "\"initialize\"") != NULL) {
            snprintf(resp_buf, sizeof(resp_buf),
                     "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"protocolVersion\":\"2024-11-05\","
                     "\"serverInfo\":{\"name\":\"zcengine-mcp\",\"version\":\"0.1.0\"},"
                     "\"capabilities\":{\"tools\":{}}}}",
                     rpc_id);
        } else if (strstr(body, "\"tools/list\"") != NULL) {
            snprintf(resp_buf, sizeof(resp_buf),
                     "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"tools\":["
                     "{\"name\":\"engine_describe_api\",\"description\":\"Return compact ZCEngine SoA tables, phases, and tier names\"},"
                     "{\"name\":\"engine_doctor\",\"description\":\"Probe Vulkan 1.3 loader, OS page size, and PSO budget\"},"
                     "{\"name\":\"engine_profile\",\"description\":\"Render one deterministic frame and return per-pass timings\"},"
                     "{\"name\":\"engine_set_tier\",\"description\":\"Switch active quality tier (ultra|high|medium|low|potato)\"},"
                     "{\"name\":\"engine_capture\",\"description\":\"Render multi-view diagnostics and return spatial JSON + anomalies\"},"
                     "{\"name\":\"engine_verify_tiers\",\"description\":\"Benchmark all 5 tiers deterministically and verify real scaling\"}"
                     "]}}",
                     rpc_id);
        } else if (strstr(body, "\"tools/call\"") != NULL) {
            payload_buf[0] = '\0';
            if (strstr(body, "engine_describe_api") != NULL) {
                cb->write_describe_api(payload_buf, sizeof(payload_buf));
            } else if (strstr(body, "engine_doctor") != NULL) {
                cb->write_doctor_json(payload_buf, sizeof(payload_buf));
            } else if (strstr(body, "engine_profile") != NULL) {
                cb->write_profile_json(payload_buf, sizeof(payload_buf), current_tier);
            } else if (strstr(body, "engine_capture") != NULL) {
                cb->write_capture_json(payload_buf, sizeof(payload_buf), current_tier);
            } else if (strstr(body, "engine_verify_tiers") != NULL) {
                cb->write_verify_tiers_json(payload_buf, sizeof(payload_buf));
            } else if (strstr(body, "engine_set_tier") != NULL) {
                if (strstr(body, "\"potato\"") != NULL) current_tier = ZC_TIER_POTATO;
                else if (strstr(body, "\"low\"") != NULL) current_tier = ZC_TIER_LOW;
                else if (strstr(body, "\"medium\"") != NULL) current_tier = ZC_TIER_MEDIUM;
                else if (strstr(body, "\"high\"") != NULL) current_tier = ZC_TIER_HIGH;
                else current_tier = ZC_TIER_ULTRA;
                snprintf(payload_buf, sizeof(payload_buf),
                         "{\"ok\":true,\"active_tier\":\"%s\",\"min_mip\":%u,\"resident_mip_bytes\":%zu}",
                         zc_eng_tier_name(current_tier),
                         zc_eng_min_mip_for_tier(current_tier),
                         zc_eng_pack_resident_bytes_for_tier(current_tier));
            } else {
                snprintf(payload_buf, sizeof(payload_buf), "{\"error\":\"unknown_tool\"}");
            }
            /* Return structured JSON directly inside result for zero-friction agent callers */
            snprintf(resp_buf, sizeof(resp_buf),
                     "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"ok\"}],\"structured\":%s}}",
                     rpc_id, payload_buf[0] != '\0' ? payload_buf : "{}");
        } else {
            snprintf(resp_buf, sizeof(resp_buf),
                     "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}",
                     rpc_id);
        }

        (void)zc_eng_mcp_send_http(cli, 200, "OK", "application/json", resp_buf);
        close(cli);
        served++;
    }

    close(srv);
    return ZC_ENG_OK;
}
#else
static inline int zc_eng_mcp_serve(uint16_t port, uint32_t max_requests,
                                   const ZcEngMcpCallbacks *cb) {
    (void)port; (void)max_requests; (void)cb;
    return ZC_ENG_ERR_OS;
}
#endif

#ifdef __cplusplus
}
#endif

#endif /* ZC_ENG_MCP_H */
