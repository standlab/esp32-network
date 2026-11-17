"""Small, single-process device configuration API."""

import json
from pathlib import Path

from fastapi import FastAPI, HTTPException
from pydantic import BaseModel, Field


DEVICES_FILE = Path(__file__).with_name("devices.json")
devices = json.loads(DEVICES_FILE.read_text())
app = FastAPI(title="ESP32 configuration demo")


class Registration(BaseModel):
    device_id: str = Field(min_length=1)
    firmware_version: str = Field(min_length=1)


class ConfigurationUpdate(BaseModel):
    heartbeat_interval_ms: int = Field(strict=True, ge=5000, le=60000)


class AppliedConfiguration(BaseModel):
    applied_revision: int = Field(strict=True, ge=1)


def save_devices():
    DEVICES_FILE.write_text(json.dumps(devices, indent=2) + "\n")


def get_device(device_id: str):
    if device_id not in devices:
        raise HTTPException(status_code=404, detail="Unknown device")
    return devices[device_id]


@app.post("/api/v1/devices/register")
def register_device(registration: Registration):
    device = devices.setdefault(registration.device_id, {
        "device_id": registration.device_id,
        "config": {"revision": 1, "heartbeat_interval_ms": 5000},
        "applied_revision": 0,
    })
    device["firmware_version"] = registration.firmware_version
    save_devices()
    return {"registered": True, "config_revision": device["config"]["revision"]}


@app.get("/api/v1/devices/{device_id}")
def read_device(device_id: str):
    # Inspect desired configuration and the last revision reported by ESP32.
    return get_device(device_id)


@app.get("/api/v1/devices/{device_id}/config")
def read_configuration(device_id: str):
    return get_device(device_id)["config"]


@app.patch("/api/v1/admin/devices/{device_id}/config")
def update_configuration(device_id: str, update: ConfigurationUpdate):
    config = get_device(device_id)["config"]
    if config["heartbeat_interval_ms"] != update.heartbeat_interval_ms:
        config["heartbeat_interval_ms"] = update.heartbeat_interval_ms
        config["revision"] += 1
        save_devices()
    return config


@app.post("/api/v1/devices/{device_id}/config-applied")
def report_configuration(device_id: str, report: AppliedConfiguration):
    device = get_device(device_id)
    if report.applied_revision > device["config"]["revision"]:
        raise HTTPException(status_code=422, detail="Revision has not been assigned")
    device["applied_revision"] = max(device["applied_revision"], report.applied_revision)
    save_devices()
    return {"applied_revision": device["applied_revision"]}
