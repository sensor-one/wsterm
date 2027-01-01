//! Serial port enumeration and full-duplex transport via `serialport`.

use crate::{
    TransportCommand, TransportEvent, TransportHandle, TRANSPORT_CMD_CAPACITY,
    TRANSPORT_EVENT_CAPACITY,
};
use fosterm_core::{SerialConfig, SerialFlowControl, SerialParity};
use serialport::{DataBits, FlowControl, Parity, StopBits};
use std::io::{Read, Write};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::mpsc;

#[derive(Debug, Clone)]
pub struct DetectedSerialPort {
    pub port_name: String,
    pub description: String,
}

/// Enumerate all available serial COM ports on the host OS.
pub fn list_serial_ports() -> Vec<DetectedSerialPort> {
    let Ok(ports) = serialport::available_ports() else {
        return Vec::new();
    };
    ports
        .into_iter()
        .map(|p| {
            let desc = match p.port_type {
                serialport::SerialPortType::UsbPort(usb) => usb
                    .product
                    .or(usb.manufacturer)
                    .unwrap_or_else(|| "USB Serial".into()),
                serialport::SerialPortType::PciPort => "PCI Serial".into(),
                serialport::SerialPortType::BluetoothPort => "Bluetooth Serial".into(),
                serialport::SerialPortType::Unknown => "Serial Port".into(),
            };
            DetectedSerialPort {
                port_name: p.port_name,
                description: desc,
            }
        })
        .collect()
}

pub fn spawn_serial(
    cfg: SerialConfig,
    on_wake: Arc<dyn Fn() + Send + Sync>,
) -> anyhow::Result<(TransportHandle, mpsc::Receiver<TransportEvent>)> {
    let data_bits = match cfg.data_bits {
        5 => DataBits::Five,
        6 => DataBits::Six,
        7 => DataBits::Seven,
        _ => DataBits::Eight,
    };
    let stop_bits = match cfg.stop_bits {
        2 => StopBits::Two,
        _ => StopBits::One,
    };
    let parity = match cfg.parity {
        SerialParity::Odd => Parity::Odd,
        SerialParity::Even => Parity::Even,
        SerialParity::None => Parity::None,
    };
    let flow = match cfg.flow_control {
        SerialFlowControl::Software => FlowControl::Software,
        SerialFlowControl::Hardware => FlowControl::Hardware,
        SerialFlowControl::None => FlowControl::None,
    };

    let mut port = serialport::new(&cfg.port_name, cfg.baud_rate)
        .data_bits(data_bits)
        .stop_bits(stop_bits)
        .parity(parity)
        .flow_control(flow)
        .timeout(Duration::from_millis(50))
        .open()?;

    let mut reader = port.try_clone()?;
    let stop_flag = Arc::new(AtomicBool::new(false));

    let (ev_tx, ev_rx) = mpsc::channel(TRANSPORT_EVENT_CAPACITY);
    let (cmd_tx, mut cmd_rx) = mpsc::channel(TRANSPORT_CMD_CAPACITY);

    let _ = ev_tx.try_send(TransportEvent::Connected);
    on_wake();

    let stop_read = stop_flag.clone();
    let ev_tx_read = ev_tx.clone();
    let wake_read = on_wake.clone();
    std::thread::Builder::new()
        .name("fosterm-serial-read".into())
        .spawn(move || {
            let mut buf = [0u8; 4096];
            while !stop_read.load(Ordering::Relaxed) {
                match reader.read(&mut buf) {
                    Ok(0) => {}
                    Ok(n) => {
                        if ev_tx_read
                            .blocking_send(TransportEvent::Output(buf[..n].to_vec()))
                            .is_err()
                        {
                            break;
                        }
                        wake_read();
                    }
                    Err(e) if e.kind() == std::io::ErrorKind::TimedOut => continue,
                    Err(e) => {
                        let _ = ev_tx_read.blocking_send(TransportEvent::Disconnected(format!(
                            "Serial read error: {e}"
                        )));
                        wake_read();
                        return;
                    }
                }
            }
            let _ = ev_tx_read.blocking_send(TransportEvent::Disconnected("Serial port closed".into()));
            wake_read();
        })?;

    std::thread::Builder::new()
        .name("fosterm-serial-write".into())
        .spawn(move || {
            while let Some(cmd) = cmd_rx.blocking_recv() {
                match cmd {
                    TransportCommand::SendBytes(data) => {
                        if port.write_all(&data).is_err() {
                            break;
                        }
                        let _ = port.flush();
                    }
                    TransportCommand::Resize { .. } | TransportCommand::OpenSftp => {}
                    TransportCommand::Close => break,
                }
            }
            stop_flag.store(true, Ordering::Relaxed);
        })?;

    Ok((TransportHandle { cmd_tx }, ev_rx))
}
