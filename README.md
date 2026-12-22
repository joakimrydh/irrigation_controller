# Irrigation controller

Irrigation controller for automated garden watering. Controls ON time for 8
zones/relays (expandable).

Based on an ESP8266 and controlled via MQTT or physical buttons on the box. The watering
needs are not controlled in this project but needs to be calculated using external
sensors and logic. We use manual watering through Home Assistant.

## Usage

The Home Assistant "control panel" is implemented using simple mqtt entities:

![Control panel](./docs/panel.jpg)


'''yaml
mqtt:
  switch:
    - name: "uf_outside_irrigation_queue"
      device_class: switch
      command_topic: "home/uf_outside/irrigation"
      payload_on: "{'q':{'state':'ON'}}"
      payload_off: "{'q':{'state':'OFF'}}"
      state_on: "ON"
      state_off: "OFF"
      state_topic: "home/uf_outside/irrigation/status"
      value_template: "{{ value_json.q.state }}"
      availability:
        - topic: "home/uf_outside/irrigation/available"

  button:
    - unique_id: uf_outside_irrigation_zone0_off
      name: "uf_outside_irrigation_zone0_off"
      command_topic: "home/uf_outside/irrigation"
      payload_press: "{'z0':0}"
      availability:
        - topic: "home/uf_outside/irrigation/available"

    - unique_id: uf_outside_irrigation_zone1_add_300
      name: "uf_outside_irrigation_zone1_add_300"
      command_topic: "home/uf_outside/irrigation"
      payload_press: "{'z1':300}"
      availability:
        - topic: "home/uf_outside/irrigation/available"
    - unique_id: uf_outside_irrigation_zone1_off
      name: "uf_outside_irrigation_zone1_off"
      command_topic: "home/uf_outside/irrigation"
      payload_press: "{'z1':0}"
      availability:
        - topic: "home/uf_outside/irrigation/available"

  binary_sensor:
    - name: irrigation_queue_state
      state_topic: "home/uf_outside/irrigation/status"
      value_template: "{{ value_json.q.state }}"
      availability:
        - topic: "home/uf_outside/irrigation/available"
    - name: irrigation_zone1_state
      device_class: moisture
      state_topic: "home/uf_outside/irrigation/status"
      value_template: "{{ value_json.z1.state }}"
      availability:
        - topic: "home/uf_outside/irrigation/available"

  sensor:
    - name: irrigation_zone1_duration
      state_topic: "home/uf_outside/irrigation/status"
      value_template: "{{ value_json.z1.d }}"
      device_class: duration
      unit_of_measurement: s
      availability:
        - topic: "home/uf_outside/irrigation/available"
'''


## Hardware

The hardware consists of en ESP8266 together with a 8ch relay board controlled with a
74HC595 shift register.

As the ESP8266 does not have enough GPIOs, the buttons and leds are connected using
charlieplexing.

![Project hardware](./docs/irrigation_controller.jpg)

Typical garden water valves are driven using 24V AC, so a step-down converter is used to power the ESP and relay board.
