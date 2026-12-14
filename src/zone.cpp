
#include "zone.h"

Zone::Zone(uint8_t i) {
    _index = i;
    index = i;
    enabled = true;
    active = false;
    time = 0;
}

void Zone::print_index() {
    Serial.print("z");
    Serial.print(index);
    if (index != _index) {
        Serial.print("(");
        Serial.print(_index);
        Serial.print(")");
    }
}


void Zone::enable(bool state) {
    // Set enabled flag to the supplied state.
    // Used to enable/disable a zone regardless of its current time.
    print_index();
    Serial.print("->enable(");
    Serial.print(state);
    Serial.println(")");
    enabled = state;
}

void Zone::activate(bool state) {
    // Set enabled flag to the supplied state.
    // Used to turn on/off the zone output
    if (active != state) {
        print_index();
        Serial.print("->activate(");
        Serial.print(state);
        Serial.println(")");
    }
    active = state;
}

uint8_t Zone::is_active() {
    // Returns bitmask value for the zone output.
    return (enabled && active) << (index-1);
}

void Zone::add(uint16_t t) {
    // Adds t to the time the zone should be active.
    // Sending t = 0 sets the zone time to 0.
    print_index();
    Serial.print("->add(): ");
    if (t == 0) {
        Serial.println("0 > 0");
        time = 0;
        active = false;
        index = _index; // reset index back to original value (useful only for zone0).
    } else {
        if (time > time + t) {
            time = 65535;
        } else {
            time += t;
        }
        Serial.print("+");
        Serial.print(t);
        Serial.print(" > ");
        Serial.println(time);
    }
}

uint8_t Zone::update() {
    // Updates the zone time and changes the active state if time reaches 0.
    // Returns the result from is_active()
    // print_index();
    // Serial.print("->update() time = ");
    // Serial.println(time);
    if (time) {
        print_index();
        Serial.print("->update() time = ");
        Serial.println(time);
    }

    if (is_active()) {
        if (time == 0) {
            active = false;
            print_index();
            Serial.println("->update(): deactivate");
        } else {
            time--;
        }
    }
    return is_active();
}

uint16_t Zone::get_time() {
    return time;
}

void Zone::update_index(uint8_t i) {
    // Special function that should only be used on the zone being controlled by the buttons.
    index = i;
    time = 0; // Reset time in case this happens when zone is active.
}

uint8_t Zone::get_index() {
    return index;
}
