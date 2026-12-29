#ifndef __AUDIO_PIPE_HPP__
#define __AUDIO_PIPE_HPP__

#include <atomic>
#include <cstdint>
#include <string>
#include <list>
#include <mutex>
#include <queue>
#include <unordered_map>
#include <thread>
#include <vector>

#include <libwebsockets.h>

namespace drachtio {

  class AudioPipe {
  public:
    enum LwsState_t {
      LWS_CLIENT_IDLE,
      LWS_CLIENT_CONNECTING,
      LWS_CLIENT_CONNECTED,
      LWS_CLIENT_FAILED,
      LWS_CLIENT_DISCONNECTING,
      LWS_CLIENT_DISCONNECTED
    };
    enum NotifyEvent_t {
      CONNECT_SUCCESS,
      CONNECT_FAIL,
      CONNECTION_DROPPED,
      CONNECTION_CLOSED_GRACEFULLY,
      MESSAGE,
      BINARY
    };
    typedef void (*log_emit_function)(int level, const char *line);
    typedef void (*notifyHandler_t)(const char *sessionId, const char* bugname, NotifyEvent_t event, const char* message, const char* binary, size_t binary_len );

    struct lws_per_vhost_data {
      struct lws_context *context;
      struct lws_vhost *vhost;
      const struct lws_protocols *protocol;
    };

    static void initialize(const char* protocolName, int loglevel, log_emit_function logger);
    static bool deinitialize();
    static bool lws_service_thread();

    // constructor
    AudioPipe(const char* uuid, const char* host, unsigned int port, const char* path, int sslFlags, 
      size_t bufLen, size_t minFreespace, const char* username, const char* password, char* bugname,
      int bidirectional_audio, bool timestamp_header, notifyHandler_t callback);
    ~AudioPipe();  

    LwsState_t getLwsState(void) { return m_state; }
    void connect(void);
    void bufferForSending(const char* text);
    size_t binarySpaceAvailable(void) {
      return m_audio_buffer_max_len - m_audio_buffer_write_offset;
    }
    size_t binaryMinSpace(void) {
      return m_audio_buffer_min_freespace;
    }
    char * binaryWritePtr(void) { 
      return (char *) m_audio_buffer + m_audio_buffer_write_offset;
    }
    void binaryWritePtrAdd(size_t len, uint64_t received_us) {
      m_audio_buffer_write_offset += len;
      m_audio_buffer_received_us = received_us;
    }
    // empties the buffer
    void binaryWritePtrResetToZero(void) {
      m_audio_buffer_write_offset = audioStartOffset();
    }
    void lockAudioBuffer(void) {
      m_audio_mutex.lock();
    }
    void unlockAudioBuffer(void) ;
    bool hasBasicAuth(void) {
      return !m_username.empty() && !m_password.empty();
    }

    void getBasicAuth(std::string& username, std::string& password) {
      username = m_username;
      password = m_password;
    }

    void do_graceful_shutdown();
    bool isGracefulShutdown(void) {
      return m_gracefulShutdown;
    }

    bool is_bidirectional_audio_stream() {
      return m_bidirectional_audio_stream;
    }

    void close() ;

    // queue an individual binary packet (e.g. OPUS frame) to be sent as a separate WS binary message
    void queueBinaryPacket(const uint8_t* data, size_t len, uint64_t received_us);

    // wall clock, epoch us; not switch_time_now(), which is monotonic plus an offset from the last sync
    static uint64_t wallClockUs(void);

    // no default constructor or copying
    AudioPipe() = delete;
    AudioPipe(const AudioPipe&) = delete;
    void operator=(const AudioPipe&) = delete;

  private:
    static std::thread serviceThread;

    static int lws_callback(struct lws *wsi, enum lws_callback_reasons reason, void *user, void *in, size_t len); 
    static struct lws_context *context;
    static std::string protocolName;
    static std::mutex mutex_connects;
    static std::mutex mutex_disconnects;
    static std::mutex mutex_writes;
    static std::list<AudioPipe*> pendingConnects;
    static std::list<AudioPipe*> pendingDisconnects;
    static std::list<AudioPipe*> pendingWrites;
    static log_emit_function logger;

    static std::mutex mapMutex;
    static bool stopFlag;

    static AudioPipe* findAndRemovePendingConnect(struct lws *wsi);
    static AudioPipe* findPendingConnect(struct lws *wsi);
    static void addPendingConnect(AudioPipe* ap);
    static void addPendingDisconnect(AudioPipe* ap);
    static void addPendingWrite(AudioPipe* ap);
    static void processPendingConnects(lws_per_vhost_data *vhd);
    static void processPendingDisconnects(lws_per_vhost_data *vhd);
    static void processPendingWrites(void);
    
    bool connect_client(struct lws_per_vhost_data *vhd);

    struct BinaryPacket {
      std::vector<uint8_t> buf;  // audio from audioStartOffset()
      uint64_t received_us;
    };

    // Timestamp header, big-endian: version u8, header length u8, reserved u16,
    // receive time u64, send time u64 (both epoch us). Version 1 (tag v1.0.3) had no receive time.
    static const uint8_t TS_HEADER_VERSION = 2;
    static const size_t TS_HEADER_LEN = 20;

    // audio starts after the LWS_PRE bytes that lws_write() needs, and the timestamp header if it is on
    size_t audioStartOffset(void) const {
      return LWS_PRE + m_ts_header_len;
    }

    // buf holds len bytes of audio from audioStartOffset(); returns what lws_write() does
    int sendAudio(struct lws *wsi, uint8_t *buf, size_t len, uint64_t received_us);

    LwsState_t m_state;
    std::string m_uuid;
    std::string m_host;
    std::string m_bugname;
    unsigned int m_port;
    std::string m_path;
    std::list<std::string> m_metadata_list;
    std::mutex m_text_mutex;
    std::mutex m_audio_mutex;
    int m_sslFlags;
    struct lws *m_wsi;
    uint8_t *m_audio_buffer;
    size_t m_audio_buffer_max_len;
    size_t m_audio_buffer_write_offset;
    size_t m_audio_buffer_min_freespace;
    uint64_t m_audio_buffer_received_us;    // of the newest frame in the buffer
    uint8_t* m_recv_buf;
    uint8_t* m_recv_buf_ptr;
    size_t m_recv_buf_len;
    struct lws_per_vhost_data* m_vhd;
    notifyHandler_t m_callback;
    log_emit_function m_logger;
    std::string m_username;
    std::string m_password;
    std::atomic<bool> m_gracefulShutdown;   // set by the API thread, read by the lws thread
    bool m_gracefulShutdownFrameSent;       // lws thread only
    bool m_bidirectional_audio_stream;
    std::queue<BinaryPacket> m_binary_packet_queue;
    const size_t m_ts_header_len;           // 0 when the header is off
  };

} // namespace drachtio

#endif
