#ifndef LED_H
#define LED_H

/* 50 Hz task: DS2 (arm state), DS3 (fault bursts), buzzer (drone failsafe). */
void led_task(void *arg);

#endif /* LED_H */
