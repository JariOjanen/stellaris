//*****************************************************************************
//
// spy.h - Application controller: owns the active sniffer and capture state.
//
//*****************************************************************************

#ifndef __SPY_H__
#define __SPY_H__

void spy_init(void);
void spy_poll(void);

int spy_select(const char *pcBus);
int spy_set(const char *pcKey, const char *pcValue);
void spy_live(void);
void spy_capture(void);
void spy_stop(void);
void spy_dump(void);
void spy_status(void);
void spy_info(void);
int spy_is_live(void);

#endif // __SPY_H__
