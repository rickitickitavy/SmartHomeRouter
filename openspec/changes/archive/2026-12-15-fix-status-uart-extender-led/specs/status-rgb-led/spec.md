# Spec Delta

## MODIFIED Requirements

### Requirement: Host pulses LED1 and LED2 for MQTT device traffic

After host boot indication is cleared, the host SHALL hold **LED1** ON only while an inbound MQTT packet is being received and processed, turning it OFF when processing finishes with no trailing pulse. The host SHALL pulse **LED2** for 0.1 seconds when it publishes a device state message. LED3 SHALL NOT pulse for MQTT traffic, LED4 SHALL stay on while the local broker listens, and LED5 SHALL NOT flash for those events.

#### Scenario: MQTT device command received

- **WHEN** the host is ready, receives an MQTT message on a registered device command topic, and processes it
- **THEN** host LED1 is ON while the packet is being processed and turns OFF when processing completes, without remaining on for a 0.1 s tail

#### Scenario: MQTT device state published

- **WHEN** the host is ready and successfully publishes a device state message
- **THEN** host LED2 is on for 0.1 seconds

#### Scenario: Local broker inbound packet uses the same processing LED

- **WHEN** the host uses SERVER TYPE `local` and an MQTT client publishes a packet that the local broker delivers to the host message handler
- **THEN** host LED1 is ON only during that packet's processing and OFF after the handler returns

#### Scenario: Concurrent inbound packets

- **WHEN** two inbound MQTT packets are processed with overlapping processing windows
- **THEN** LED1 remains ON until both processing windows have completed and turns OFF thereafter
