
#ifndef ZONE_H
#define ZONE_H
#include <Arduino.h>

class Zone{
    private:
        uint8_t index;
        uint8_t _index;
        bool enabled;
        bool active;
        uint16_t time;
        void print_index();

    public:
        Zone(uint8_t i);
        void enable(bool state);
        void activate(bool state=true);
        uint8_t is_active();
        void add(uint16_t t);
        uint8_t update();
        uint16_t get_time();
        void update_index(uint8_t i);
        uint8_t get_index();
};

#endif
