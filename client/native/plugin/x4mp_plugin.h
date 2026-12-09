#pragma once
/* C ABI for the X4MP native plugin. Designed so the Lua side (ffi.load) only has to:
 *   x4mp_connect once, then each frame: x4mp_submit_local(ship transform) ; x4mp_update() ;
 *   while (x4mp_next_op(&op)) apply op to the game.
 * The DLL never calls into X4, so all of it is testable without the game. */
#include <stdint.h>
#ifdef _WIN32
#define X4MP_API __declspec(dllexport)
#else
#define X4MP_API __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif

enum { X4MP_OP_SPAWN = 1, X4MP_OP_MOVE = 2, X4MP_OP_DESPAWN = 3 };
enum { X4MP_ST_IDLE = 0, X4MP_ST_CONNECTING, X4MP_ST_CONNECTED, X4MP_ST_REJECTED, X4MP_ST_FAILED };

typedef struct X4MPOp {
    int32_t  type;
    uint32_t net_id;
    /* pos[3], quat xyzw[4], linear vel[3], angular vel[3] ; metres, m/s, rad/s */
    float    t[13];
} X4MPOp;

X4MP_API int  x4mp_abi_version(void);                      /* currently 1 */
X4MP_API int  x4mp_connect(const char* ipv4, int port, uint32_t sector, float max_speed);
X4MP_API void x4mp_disconnect(void);
X4MP_API int  x4mp_state(void);                            /* X4MP_ST_* */
X4MP_API uint32_t x4mp_local_net_id(void);
X4MP_API void x4mp_submit_local(const float t[13]);        /* latest local ship transform */
X4MP_API void x4mp_update(void);                           /* call once per frame */
X4MP_API int  x4mp_next_op(X4MPOp* out);                   /* 1 = filled, 0 = queue empty */

#ifdef __cplusplus
}
#endif
