/*
v5:
    Transition to zone objects for keeping zone times and states.
    Disable ArtuinoOTA as it does not work with the current network setup.

v4:
    Simplify button usage, does not need to be as complicated as it is.
    Pressing a button should toggle the state of that output.
    If it is off, turn on for set time. Long press keeps valve on until button is released.
    If it is on, turn off. Long press turns off when button is released.

    Pressing any button when there is a queue pauses the whole queue and the valve for the pressed
    button opens following the above on/off logic.
    Pressing the button for an active valve that is on because of the schedule closes the valve and
    pauses the queue.

    Make sure that queued zones switch with an overlap of a second of two to reduce pipe stress.

    Add indicator that queue is paused by blinking status LED.
    No option to start the queue locally at the moment.
*/

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
// #include <ArduinoOTA.h>

#include "src/zone.h"
#include "secrets.h"

#define clockPin D0
#define dataPin D1
#define latchPin D2
#define buttonPin0 D3
#define buttonPin1 D5
#define buttonPin2 D6
#define buttonPin3 D7

#define NODE_ID             "irrigation"
#define BASE_TOPIC          "home/uf_outside/irrigation"
#define STATUS_TOPIC        "home/uf_outside/irrigation/status"
#define AVAILABILITY_TOPIC  "home/uf_outside/irrigation/available"

const int MQTT_DATA_BUFFER_SIZE = 512;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient, MQTT_SERVER, MQTT_PORT);
uint8_t connection_retries = 50;

unsigned long current_millis;
const uint8_t ZONE_SELECT_OVERLAP = 2;

unsigned long second_tick_timer = 0;
const unsigned long SECOND_DELAY = 1000UL;

unsigned long heartbeat_timer = 0;
const unsigned long HEARTBEAT_DELAY = 300 * 1000UL;

const uint8_t ZONE_COUNT = 8;
// zones is one item longer than the number of relays.
// zones[0] is a filler zone used for handling the manual zone.
Zone *zones[ZONE_COUNT+1];

uint8_t zone_queue[ZONE_COUNT] = {0,0,0,0,0,0,0,0};

uint8_t output_mask = 0;
uint8_t output_mask_last = 0;

bool queue_paused = false;
bool queue_paused_last = false;

const uint8_t BUTTON_PORT_COUNT = 4;
uint8_t button_ports[BUTTON_PORT_COUNT] = {buttonPin1, buttonPin2, buttonPin3, buttonPin0};
uint8_t button_port_active = 0; // Output port set low, selects a group of buttons
uint8_t button_port_detected = 0; // Input port where pressed button is detected
uint8_t current_button = 0;
uint8_t current_button_count = 0;
uint8_t serial_button_state = 0;
const uint8_t LONG_PRESS_COUNT = 100;
unsigned long button_read_timer = 0;
const unsigned long BUTTON_READ_DELAY = 10UL;

uint8_t indicator_state = HIGH;
uint8_t indicator_paused_counter = 0;
unsigned long indicator_timer = 0;
const unsigned long INDICATOR_DELAY = 500UL;
const unsigned long INDICATOR_PAUSED_DELAY = 300UL;

void indicator_on() {
    indicator_state = LOW;
    digitalWrite(LED_BUILTIN, LOW);
    indicator_timer = millis();
}


void set_active_zones(uint8_t zone_mask, bool publish=true) {
    Serial.print("Changing relay states to ");
    for (uint8_t i=0;i<8;i++) {
        if (zone_mask & (1<<(7-i))) {
            Serial.print("O");
        } else {
            Serial.print(".");
        }
    }
    Serial.println("");

    digitalWrite(latchPin, LOW);
    shiftOut(dataPin, clockPin, MSBFIRST, zone_mask);
    digitalWrite(latchPin, HIGH);
    if (publish) {
        publish_state();
    }
}


void publish_state() {
    StaticJsonDocument<MQTT_DATA_BUFFER_SIZE> root;

    root["q"]["state"] = !queue_paused ? "ON" : "OFF";
    char zone_x[4] = "zx";
    char _i[3];
    // Read each zone for data
    uint8_t manual_index = zones[0]->get_index();
    for (byte i = 1;i < ZONE_COUNT+1;i++) {
        itoa(i, _i, 10);
        zone_x[1] = _i[0];
        zone_x[2] = _i[1];
        if (i == manual_index) {
            bool is_active = zones[0]->is_active();
            root[zone_x]["state"] = (is_active) ? "ON" : "OFF";
            root[zone_x]["d"] = zones[0]->get_time() + is_active;
        } else {
            bool is_active = zones[i]->is_active();
            root[zone_x]["state"] = (is_active) ? "ON" : "OFF";
            root[zone_x]["d"] = zones[i]->get_time() + is_active;
        }
    }

    mqtt_publish(STATUS_TOPIC, root, true);
}


void handle_mqtt_data(const MQTT::Publish& pub) {
    indicator_on();
    if (pub.payload_len()) {
        Serial.print("Received \"");Serial.print(pub.payload_string());Serial.print("\" on \"");Serial.print(pub.topic());Serial.println("\"");

        StaticJsonDocument<256> message;
        auto error = deserializeJson(message, pub.payload(), pub.payload_len());
        if (error) {
            Serial.print(F("deserializeJson() failed with code "));
            Serial.println(error.c_str());
        } else {
            bool publish = false;
            Serial.println("data ok");

            if (message.containsKey("q")) {
                const char* paused = message["q"]["state"];
                if (paused) {
                    queue_paused = (paused[1] == 'F' || paused[1] == 'f');
                    publish = true;
                }
            }

            char zone_x[4] = "zx";
            char zone_0[4] = "z0";
            char _i[3];
            // Read each zone for data
            for (byte i = 1;i <= ZONE_COUNT; i++) {
                itoa(i, _i, 10);
                zone_x[1] = _i[0];
                zone_x[2] = _i[1];
                uint16_t _time = 65535;

                // If z0 is set, use that time
                if (message.containsKey(zone_0)) {
                    _time = message[zone_0];
                    Serial.println("z0: apply to all");
                }

                // Use time from message.
                if (message.containsKey(zone_x)) {
                    _time = message[zone_x];
                }

                // Check if _time is set
                if (_time != 65535) {
                    zones[i]->add(_time);
                    publish = true;

                    // Handle queue
                    if (_time) {
                        // Find the next free spot in the queue and add current zone there.
                        for (uint8_t zqi = 0; zqi < ZONE_COUNT; zqi++) {
                            // If zone is in queue, we are done.
                            if (zone_queue[zqi] == i) {
                                break;
                            }
                            // If the spot is free, add the zone.
                            if (zone_queue[zqi] == 0) {
                                zone_queue[zqi] = i;
                                break;
                            }
                        }
                        // This makes the next second check happen as soon as possible, if the current zone is the first in he queue.
                    } else {
                        // If time is 0, remove zone from queue and move the rest one step up.
                        bool move = false;
                        for (uint8_t zqi = 0; zqi < ZONE_COUNT; zqi++) {
                            // Find current zone in queue.
                            if (zone_queue[zqi] == i) {
                                move = true;
                            }
                            // If move is set, copy the next zone to the current spot.
                            if (move) {
                                if (zqi+1 < ZONE_COUNT) {
                                    // All zones move one step to the left.
                                    zone_queue[zqi] = zone_queue[zqi+1];
                                } else {
                                    // Handle the last queue spot.
                                    zone_queue[zqi] = 0;
                                }
                            }
                        }
                    }
                    if (i == zone_queue[0]) {
                        second_tick_timer = current_millis + SECOND_DELAY;
                    }

                    Serial.print("queue: ");
                    for (uint8_t zqi = 0; zqi < ZONE_COUNT; zqi++) {
                        Serial.print(zone_queue[zqi]);
                        Serial.print(" ");
                    }
                    Serial.println("");

                }
            }
            if (publish) {
                publish_state();
            }
        }
    }
}


void setup() {
    digitalWrite(LED_BUILTIN, HIGH); // Turn off LED
    pinMode(LED_BUILTIN, OUTPUT);

    pinMode(latchPin, OUTPUT);
    pinMode(dataPin, OUTPUT);
    pinMode(clockPin, OUTPUT);
    // Turn off all zones
    set_active_zones(0, false);

    // Create zone objects
    for (uint8_t i = 0; i <= ZONE_COUNT; i++) {
        zones[i] = new Zone(i);
    }

    for (uint8_t i = 0; i < BUTTON_PORT_COUNT; i++){
        pinMode(button_ports[i], INPUT_PULLUP);
    }

    Serial.begin(115200);
    Serial.println("");
    delay(5500);
    Serial.println("");

    WiFi.mode(WIFI_STA);
    WiFi.hostname(NODE_ID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);

    while ((WiFi.status() != WL_CONNECTED) && connection_retries--) {
        Serial.print(".");
        digitalWrite(LED_BUILTIN, LOW);
        delay(250);
        digitalWrite(LED_BUILTIN, HIGH);
        delay(250);
    }
    Serial.println(".");

    if (WiFi.status() == WL_CONNECTED) {
        Serial.print("WiFi connected - IP: ");Serial.println(WiFi.localIP());
        delay(500);

        mqttClient.set_callback(handle_mqtt_data);

        while (!mqttClient.connect(MQTT::Connect(NODE_ID)
                                   .set_keepalive(15)
                                   .set_auth(MQTT_USER, MQTT_PASS)
                                   .set_will(AVAILABILITY_TOPIC, "offline", 0, true))
                                   && connection_retries--) {
            delay(1000);
        }

        if(mqttClient.connected()) {
            mqttClient.subscribe(BASE_TOPIC);
            Serial.println("MQTT connected");
            for(int i=0; i<10; i++)  {
                digitalWrite(LED_BUILTIN, LOW);
                delay(50);
                digitalWrite(LED_BUILTIN, HIGH);
                delay(50);
            }
        } else {
            Serial.print("Could not connect to MQTT server... restarting...");
            delay(1000);
            ESP.restart();
        }
    } else {
        Serial.print("Could not connect to WiFi... restarting...");
        delay(1000);
        ESP.restart();
    }

    // ArduinoOTA_setup();

    Serial.println("Setup done");

    mqtt_publish(AVAILABILITY_TOPIC, "online", true);
    publish_state();
}


void loop() {

    current_millis = millis();

    // Serial handling.
    if (Serial.available() > 0) {
        char incomingByte = Serial.read();
        Serial.print("Received: ");Serial.println(incomingByte);

        if ('a' <= incomingByte && incomingByte <= 'h') {
            serial_button_state = 2;
            if (current_button == 0) {
                current_button = incomingByte - 'a' + 1;
                Serial.print("Button ");
                Serial.print(current_button);
                Serial.println(" pressed");
            }
        } else if ('A' <= incomingByte && incomingByte <= 'H') {
            current_button = incomingByte - 'A' + 1;
            serial_button_state = 1;
            Serial.print("Button ");
            Serial.print(current_button);
            Serial.println(" pressed");

        } else if (incomingByte == 'q') {
            queue_paused = 1 - queue_paused;
        }
    }

    // Check if queue pause status has changed.
    if (queue_paused_last != queue_paused) {
        queue_paused_last = queue_paused;

        for (byte i = 1;i <= ZONE_COUNT; i++) {
            zones[i]->enable(!queue_paused);
        }

        Serial.print("queue paused: ");
        Serial.println(queue_paused);
    }

    if (current_millis - second_tick_timer >= SECOND_DELAY) {
        second_tick_timer = current_millis;

        // Check if it is time to advance the queue.
        // This should be done if the first zone in the queue has ZONE_SELECT_OVERLAP seconds left.
        if (zone_queue[0] != 0 && zones[zone_queue[0]]->get_time() <= ZONE_SELECT_OVERLAP) {
            for (uint8_t zqi=0;zqi<ZONE_COUNT-1;zqi++) {
                zone_queue[zqi] = zone_queue[zqi+1];
            }
            zone_queue[ZONE_COUNT-1] = 0;

            Serial.print("queue: ");
            for (uint8_t zqi = 0; zqi < ZONE_COUNT; zqi++) {
                Serial.print(zone_queue[zqi]);
                Serial.print(" ");
            }
            Serial.println("");
        }

        // Make sure that the first zone in the queue is active, if there is a zone.
        if (zone_queue[0] != 0) {
            zones[zone_queue[0]]->activate();
        }


        // Calculate the outputs.
        output_mask = 0;
        uint16_t publish_time = 0;
        for (uint8_t i = 0; i <= ZONE_COUNT; i++) {
            if (publish_time == 0) {
                publish_time = zones[i]->get_time();
            }
            output_mask |= zones[i]->update();
            if (output_mask == 0) {
                publish_time = 0;
            }
        }

        // Write the new output states if a change has happened.
        if (output_mask_last != output_mask) {
            output_mask_last = output_mask;
            set_active_zones(output_mask);
            publish_time = 0;
        }

        if (publish_time && publish_time%5 == 0) {
            publish_state();
        }
    }

    if (current_millis - button_read_timer >= BUTTON_READ_DELAY) {
        button_read_timer = current_millis;

        if (current_button == 0) {
            // If no button is pressed, scan all buttons
            pinMode(button_ports[button_port_active], OUTPUT);
            digitalWrite(button_ports[button_port_active], LOW);

            button_port_detected = 255;
            for (uint8_t i=0;i<BUTTON_PORT_COUNT;i++) {
                if (i != button_port_active && digitalRead(button_ports[i]) == 0) {
                    // Save which port was detected to be able to keep checking that input
                    button_port_detected = i;
                    digitalWrite(LED_BUILTIN, LOW);
                    break;
                }
            }

            if (button_port_detected < 255) {
                // If any button was pressed, check which one it was and set current button
                if (button_port_active == 0) {
                    if (button_port_detected == 1) {
                        current_button = 1;
                    } else if (button_port_detected == 2) {
                        current_button = 2;
                    } else if (button_port_detected == 3) {
                        current_button = 3;
                    }
                } else if (button_port_active == 1) {
                    if (button_port_detected == 0) {
                        current_button = 4;
                    } else if (button_port_detected == 2) {
                        current_button = 5;
                    } else if (button_port_detected == 3) {
                        current_button = 6;
                    }
                } else if (button_port_active == 2) {
                    if (button_port_detected == 0) {
                        current_button = 7;
                    } else if (button_port_detected == 1) {
                        current_button = 8;
                    // } else if (button_port_detected == 3) {
                    //     current_button = 9;
                    }
                // } else if (button_port_active == 3) {
                //     if (button_port_detected == 0) {
                //         current_button = 10;
                //     } else if (button_port_detected == 1) {
                //         current_button = 11;
                //     } else if (button_port_detected == 2) {
                //         current_button = 12;
                //     }
                }
            } else {
                // If no button was pressed, clear the current output and change button port
                // This will check the next 3 buttons
                pinMode(button_ports[button_port_active], INPUT_PULLUP);
                button_port_active = (button_port_active+1)%BUTTON_PORT_COUNT;
            }
        } else {
            // If a button is pressed, only check that button to register when it is released
            uint8_t state = digitalRead(button_ports[button_port_detected]);
            if (serial_button_state != 0) {
                // Override state reading if serial_button_state is set.
                state = serial_button_state - 1;
            }
            if (current_button_count < 255) {
                current_button_count++;
            }

            bool update_seconds_timer = false;
            if (current_button_count >= LONG_PRESS_COUNT && current_button_count < 255) {
                Serial.println("Long press");
                current_button_count = 255;

                // Pause queue and switch to correct zone.
                queue_paused = 1;

                /*
                    no zone is on
                        turn on this zone
                    other zone is on/in queue
                        turn off other zone
                        turn on this zone
                    this zone is on because it is in queue
                        do nothing, handle in button release
                    this zone is on because it is triggered by button
                        change to zone0
                */
                // The order of these if-statements are important!
                if (output_mask == 0) {
                    Serial.println(">> no zone is on");
                    zones[0]->update_index(current_button);
                    zones[0]->add(3600); // Add long time for long-press.
                    zones[0]->activate();
                    update_seconds_timer = true;
                } else if (zones[0]->get_index() == current_button && zones[0]->is_active()) {
                    Serial.println(">> this zone is on because it is triggered by button");
                    Serial.println(">>   do nothing, handle in button release.");
                    update_seconds_timer = true;
                } else if (output_mask && zones[current_button]->is_active() == 0) {
                    Serial.println(">> other zone is on");
                    zones[0]->update_index(current_button);
                    zones[0]->add(3600); // Add time for the pressed button zone.
                    zones[0]->activate();
                    update_seconds_timer = true;
                } else if (zones[current_button]->is_active()) {
                    Serial.println(">> this zone is on because it is in queue");
                    zones[current_button]->add(0);
                    zones[0]->update_index(current_button);
                    zones[0]->add(3600); // Add long time for long-press.
                    zones[0]->activate();
                    update_seconds_timer = true;
                }

            } else if (state) {
                // This code block gets called when a button is not pressed anymore.
                // If the count < 255 the button was released before reaching LONG_PRESS_COUNT,
                // else it is 255 and a long press was performed.
                if (current_button_count < 255) {
                    Serial.println("Short press");

                    // Pause queue and switch to correct zone.
                    queue_paused = 1;

                    /*
                        no zone is on
                            turn on this zone
                        this zone is on because it is triggered by button
                            turn off this zone
                        other zone is on
                            turn off other zone (happens from queue paused)
                            turn on this zone
                        this zone is on because it is in queue
                            turn off this zone
                    */
                    // The order of these if-statements are important!
                    if (output_mask == 0) {
                        Serial.println(">> no zone is on");
                        zones[0]->update_index(current_button);
                        zones[0]->add(60); // Add time for the pressed button zone.
                        zones[0]->activate();
                        update_seconds_timer = true;
                    } else if (zones[0]->get_index() == current_button && zones[0]->is_active()) {
                        Serial.println(">> this zone is on because it is triggered by button");
                        zones[0]->add(0);
                        update_seconds_timer = true;
                    } else if (output_mask && zones[current_button]->is_active() == 0) {
                        Serial.println(">> other zone is on");
                        zones[0]->update_index(current_button);
                        zones[0]->add(60); // Add time for the pressed button zone.
                        zones[0]->activate();
                        update_seconds_timer = true;
                    } else if (zones[current_button]->is_active()) {
                        Serial.println(">> this zone is on because it is in queue");
                        zones[current_button]->add(0);
                        update_seconds_timer = true;
                    }
                } else if (current_button_count == 255) {
                    Serial.println("Long pressed button released");
                    zones[0]->add(0);
                    serial_button_state = 0;
                    update_seconds_timer = true;
                }

                current_button = 0;
                current_button_count = 0;
                digitalWrite(LED_BUILTIN, HIGH);
            }

            if (update_seconds_timer) {
                // This makes the next second check happen as soon as possible.
                second_tick_timer = current_millis + SECOND_DELAY;
            }
        }
    }

    if (queue_paused) {
        if (current_millis - indicator_timer >= INDICATOR_PAUSED_DELAY) {
            indicator_timer = millis();
            indicator_paused_counter++;
            if (indicator_paused_counter == 5) {
                indicator_paused_counter = 0;
            }
            if (indicator_paused_counter < 4) {
                indicator_state = 1 - indicator_state;
            }
            digitalWrite(LED_BUILTIN, indicator_state);
        }
    } else {
        indicator_paused_counter = 0;
        if (indicator_timer && current_millis - indicator_timer >= INDICATOR_DELAY) {
            indicator_timer = 0;
            indicator_state = HIGH;
            digitalWrite(LED_BUILTIN, HIGH);
        }
    }

    if (current_millis - heartbeat_timer >= HEARTBEAT_DELAY) {
        heartbeat_timer = current_millis;
        publish_state();
    }

    mqttClient.loop();

    // ArduinoOTA.handle();
}

// void ArduinoOTA_setup() {
//     ArduinoOTA.setHostname("ESP Irrigation controller v5");
//     ArduinoOTA.onStart([]() {
//         set_active_zones(0);
//         Serial.println("\nStarting OTA");
//     });
//     ArduinoOTA.onEnd([]() {
//         Serial.println("\nOTA done");
//     });
//     ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
//         int fraction = progress/(total/100);
//         if (fraction%10 == 0) {
//             digitalWrite(LED_BUILTIN, LOW);
//         } else if (fraction%10 == fraction/10) {
//             digitalWrite(LED_BUILTIN, HIGH);
//         }
//         Serial.print(".");
//     });
//     ArduinoOTA.onError([](ota_error_t error) {
//         Serial.printf("Error[%u]: ", error);
//         if (error == OTA_AUTH_ERROR) {
//             Serial.println("Auth Failed");
//         } else if (error == OTA_BEGIN_ERROR) {
//             Serial.println("Begin Failed");
//         } else if (error == OTA_CONNECT_ERROR) {
//             Serial.println("Connect Failed");
//         } else if (error == OTA_RECEIVE_ERROR) {
//             Serial.println("Receive Failed");
//         } else if (error == OTA_END_ERROR) {
//             Serial.println("End Failed");
//         }
//     });
//     ArduinoOTA.begin();
// }

void mqtt_publish(const char* topic, const JsonDocument& payload, bool ret) {
    if (!mqttClient.connected()) {
        Serial.println("Trying to publish, but MQTT connection is not active.");
        delay(1000);
        ESP.restart();
    }
    char buffer[MQTT_DATA_BUFFER_SIZE];
    serializeJson(payload, buffer);
    Serial.print("Publish \"");Serial.print(buffer);Serial.print("\" on \"");Serial.print(topic);Serial.println("\"");
    mqttClient.publish(MQTT::Publish(topic, buffer).set_retain(ret));
}

void mqtt_publish(const char* topic, const char* payload, bool ret) {
    if (!mqttClient.connected()) {
        Serial.println("Trying to publish, but MQTT connection is not active.");
        delay(1000);
        ESP.restart();
    }
    Serial.print("Publish \"");Serial.print(payload);Serial.print("\" on \"");Serial.print(topic);Serial.println("\"");
    mqttClient.publish(MQTT::Publish(topic, payload).set_retain(ret));
}
