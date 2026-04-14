#include <avr/io.h>
#include <avr/interrupt.h>
#include <stdint.h>

#define OCR1A_1HZ 15624UL
#define OCR0_1MS 249
#define BUZZER_TOGGLE_MS 500
#define MAX_HOURS 99

typedef enum { MODE_UP = 0, MODE_DOWN = 1 } mode_t;
typedef enum { STATE_RUNNING = 0, STATE_PAUSED = 1, STATE_ALARM = 2 } runstate_t;

volatile uint8_t digits_bcd[6];
volatile uint8_t active_digit = 0;

volatile uint8_t hours = 0;
volatile uint8_t minutes = 0;
volatile uint8_t seconds = 0;

volatile mode_t mode = MODE_UP;
volatile runstate_t state = STATE_RUNNING;

volatile uint32_t ms_tick = 0;
volatile uint32_t last_buzzer_toggle_ms = 0;
volatile uint8_t buzzer_on = 0;

volatile uint8_t last_pb_state = 0xFF;

/* easier defined names */
#define DIGIT_PORT PORTA
#define DIGIT_DDR  DDRA
#define DIGIT_MASK 0x3F

#define BCD_PORT PORTC
#define BCD_DDR  DDRC

#define BUTTON_PORT PORTB
#define BUTTON_PIN  PINB
#define BUTTON_DDR  DDRB

#define BUZZER_PORT PORTD
#define BUZZER_DDR  DDRD
#define BUZZER_PIN  PD0

#define LED_UP_PIN  PD4
#define LED_DOWN_PIN PD5

/* some nice functions here */
static inline void set_bcd_on_port(uint8_t bcd) {
    uint8_t tmp = PORTC & 0xF0;
    tmp |= (bcd & 0x0F);
    PORTC = tmp;
}

static inline void disable_all_digits(void) {
    DIGIT_PORT &= ~DIGIT_MASK;
}

static inline void enable_digit(uint8_t d) {
    disable_all_digits();
    DIGIT_PORT |= (1 << d);
}

static inline void update_digits_from_time(void) {
    digits_bcd[0] = (hours / 10) % 10;
    digits_bcd[1] = hours % 10;
    digits_bcd[2] = (minutes / 10) % 10;
    digits_bcd[3] = minutes % 10;
    digits_bcd[4] = (seconds / 10) % 10;
    digits_bcd[5] = seconds % 10;
}

static inline void set_time_zero(void) {
    hours = 0; minutes = 0; seconds = 0;
    update_digits_from_time();
}

static inline uint8_t time_is_zero(void) {
    return (hours == 0 && minutes == 0 && seconds == 0);
}

static void inc_time(void) {
    seconds++;
    if (seconds >= 60) {
        seconds = 0;
        minutes++;
        if (minutes >= 60) {
            minutes = 0;
            hours++;
            if (hours > MAX_HOURS) hours = 0;
        }
    }
    update_digits_from_time();
}

static void dec_time(void) {
    if (time_is_zero()) return;
    if (seconds > 0) seconds--;
    else {
        seconds = 59;
        if (minutes > 0) minutes--;
        else {
            minutes = 59;
            if (hours > 0) hours--;
        }
    }
    update_digits_from_time();
}

/* ----- all the ISRs ----- */

/* Timer 0 interrupt */
ISR(TIMER0_COMP_vect) {
    ms_tick++;

    // this for multiplexing
    // it works by having them rapidly switch where its not visible to us
    disable_all_digits();
    set_bcd_on_port(digits_bcd[active_digit]);
    enable_digit(active_digit);
    active_digit++;
    if (active_digit > 6)
    	active_digit = 0;

    // it works dont touch
    uint8_t pb = BUTTON_PIN;
    uint8_t pressed = last_pb_state & (~pb);

    // condition to decrease hours
    if (pressed & (1 << PB0)) {
        if (state == STATE_PAUSED) {
            hours = (hours == 0) ? MAX_HOURS : hours - 1;
            update_digits_from_time();
        }
    }

    // condition to increase hours
    if (pressed & (1 << PB1)) {
        if (state == STATE_PAUSED) {
            hours = (hours >= MAX_HOURS) ? 0 : hours + 1;
            update_digits_from_time();
        }
    }

    // condition to decrease minutes
    if (pressed & (1 << PB3)) {
        if (state == STATE_PAUSED) {
            if (minutes == 0) {
                minutes = 59;
                if (hours > 0)
                	hours--;
            } else minutes--;
            update_digits_from_time();
        }
    }

    // condition to increase minutes
    if (pressed & (1 << PB4)) {
        if (state == STATE_PAUSED) {
            minutes++;
            if (minutes >= 60) {
                minutes = 0;
                hours = (hours >= MAX_HOURS) ? 0 : hours + 1;
            }
            update_digits_from_time();
        }
    }

    // condition to decrease seconds why are they getting bigger
    if (pressed & (1 << PB5)) {
        if (state == STATE_PAUSED) {
            if (seconds == 0) {
                seconds = 59;
                if (minutes == 0) {
                    minutes = 59;
                    if (hours > 0)
                    	hours--;
                } else minutes--;
            } else seconds--;
            update_digits_from_time();
        }
    }

    // condition to increase seconds
    if (pressed & (1 << PB6)) {
        if (state == STATE_PAUSED) {
            seconds++;
            if (seconds >= 60) {
                seconds = 0;
                minutes++;
                if (minutes >= 60) {
                    minutes = 0;
                    hours = (hours >= MAX_HOURS) ? 0 : hours + 1;
                }
            }
            update_digits_from_time();
        }
    }

    // mode toggle code
    if (pressed & (1 << PB7)) {
        if (mode == MODE_UP) {
            mode = MODE_DOWN;
            state = STATE_PAUSED; // imma pause everything cuz it makes sense
            PORTD |= (1 << LED_DOWN_PIN);
            PORTD &= ~(1 << LED_UP_PIN);
        } else {
            mode = MODE_UP;
            PORTD |= (1 << LED_UP_PIN);
            PORTD &= ~(1 << LED_DOWN_PIN);

            BUZZER_PORT &= ~(1 << BUZZER_PIN);
            buzzer_on = 0;
            if (state == STATE_ALARM)
            	state = STATE_PAUSED;        }
    }


    last_pb_state = pb;


}

/* Timer1 interrupt for counting */
ISR(TIMER1_COMPA_vect) {
    if (state == STATE_RUNNING) {
        if (mode == MODE_UP)
        	inc_time();
        else {
            if (time_is_zero()) {
                state = STATE_ALARM;
                BUZZER_PORT |= (1 << BUZZER_PIN);
                buzzer_on = 1; // make buzzer screech
            } else dec_time();
        }
    }
}

/* interrupt 0 where the reset will work */
ISR(INT0_vect) {
    set_time_zero();
    state = STATE_RUNNING;
    BUZZER_PORT &= ~(1 << BUZZER_PIN);
    buzzer_on = 0;
    if (mode == MODE_UP) {
        PORTD |= (1 << LED_UP_PIN);
        PORTD &= ~(1 << LED_DOWN_PIN);
    } else {
        PORTD |= (1 << LED_DOWN_PIN);
        PORTD &= ~(1 << LED_UP_PIN);
    }
}

/* interrupt 1 pause */
ISR(INT1_vect) {
	state = STATE_PAUSED;

	BUZZER_PORT &= ~(1<<BUZZER_PIN);
	buzzer_on = 0; // turn off buzzer because before it would perma SCREECH
}

/* interrupt 2 resume */
ISR(INT2_vect) {
    if (state == STATE_PAUSED) {
        if (mode == MODE_DOWN && time_is_zero()) {
            state = STATE_ALARM;
            BUZZER_PORT |= (1 << BUZZER_PIN);
            buzzer_on = 1;
        } else state = STATE_RUNNING;
    }
}

/* initialize stuff */
static void io_init(void) {
    DIGIT_DDR |= DIGIT_MASK;
    DIGIT_PORT &= ~DIGIT_MASK;

    // BCD
    BCD_DDR |= 0x0F;
    BCD_PORT &= ~0x0F;

    // Buzzer
    BUZZER_DDR |= (1 << BUZZER_PIN);
    BUZZER_PORT &= ~(1 << BUZZER_PIN);

    // LEDs
    DDRD |= (1 << LED_UP_PIN) | (1 << LED_DOWN_PIN);
    PORTD &= ~((1 << LED_UP_PIN) | (1 << LED_DOWN_PIN));

    // Buttons from PB0 to PB7
    BUTTON_DDR &= ~(0xFF);
    BUTTON_PORT |= 0xFF; // enable pull up

    // internal pull up for PD2
    DDRD &= ~(1 << PD2);
    PORTD |= (1 << PD2);

    // here external pull down
    DDRD &= ~(1 << PD3);
    PORTD &= ~(1 << PD3);


    BUTTON_PORT |= (1 << PB2);

    update_digits_from_time();
}

static void timers_init(void) {
  // it works
    TCCR0 = (1 << WGM01) | (1 << CS01) | (1 << CS00);
    OCR0 = OCR0_1MS;
    TIMSK |= (1 << OCIE0);


    TCCR1B = (1 << WGM12) | (1 << CS12) | (1 << CS10);
    OCR1A = OCR1A_1HZ;
    TIMSK |= (1 << OCIE1A);
}

static void extint_init(void) {
  // setup falling rising edge stuff it works im not touching
    MCUCR &= ~(1 << ISC00);
    MCUCR |= (1 << ISC01);


    MCUCR |= (1 << ISC11) | (1 << ISC10);


    MCUCSR &= ~(1 << ISC2);

    GICR |= (1 << INT0) | (1 << INT1) | (1 << INT2);
}


int main(void) {
    cli();

    io_init();
    timers_init();
    extint_init();

    mode = MODE_UP;
    state = STATE_RUNNING;


    PORTD |= (1 << LED_UP_PIN);
    PORTD &= ~(1 << LED_DOWN_PIN);

    last_pb_state = BUTTON_PIN;

    sei();

    while (1) {} //ps look up assembly for no operation if empty then forgot
    return 0;
}
