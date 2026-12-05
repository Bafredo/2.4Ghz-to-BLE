package main

import (
	"context"
	"fmt"
	"strings"
)

type SettingsPayload struct {
	InvertX       bool    `json:"invertX"`
	InvertY       bool    `json:"invertY"`
	SwapXY        bool    `json:"swapXY"`
	InvertWheel   bool    `json:"invertWheel"`
	MotionScale   float64 `json:"motionScale"`
	CpiIndex      uint8   `json:"cpiIndex"`
	WheelDiv      uint8   `json:"wheelDiv"`
	PollMs        uint8   `json:"pollMs"`
	BleIntervalMs uint8   `json:"bleIntervalMs"`
	NoSleep       bool    `json:"noSleep"`
}

// App exposes KA9 mouse BLE configuration methods to the Wails UI.
type App struct {
	ctx  context.Context
	blue *BluezMouseClient
}

func NewApp() *App {
	return &App{
		blue: NewBluezMouseClient(),
	}
}

func (a *App) startup(ctx context.Context) {
	a.ctx = ctx
}

func (a *App) GetStatus() MouseStatus {
	return a.blue.Status()
}

func (a *App) ConnectMouse() MouseStatus {
	return a.blue.Connect()
}

func (a *App) Unlock(password string) CommandResult {
	return a.blue.SendCommand("UNLOCK " + strings.TrimSpace(password))
}

func (a *App) Lock() CommandResult {
	return a.blue.SendCommand("LOCK")
}

func (a *App) ChangePassword(newPassword string) CommandResult {
	return a.blue.SendCommand("SETPASS " + strings.TrimSpace(newPassword))
}

func (a *App) ApplySettings(s SettingsPayload) CommandResult {
	boolInt := func(b bool) int {
		if b {
			return 1
		}
		return 0
	}
	cmd := fmt.Sprintf(
		"SET ix=%d,iy=%d,sw=%d,iw=%d,sc=%.2f,cpi=%d,wd=%d,pm=%d,bm=%d,ns=%d",
		boolInt(s.InvertX),
		boolInt(s.InvertY),
		boolInt(s.SwapXY),
		boolInt(s.InvertWheel),
		s.MotionScale,
		s.CpiIndex,
		s.WheelDiv,
		s.PollMs,
		s.BleIntervalMs,
		boolInt(s.NoSleep),
	)
	return a.blue.SendCommand(cmd)
}

func (a *App) ResetDefaults() CommandResult {
	return a.blue.SendCommand("RESET")
}

func (a *App) RefreshSensor() CommandResult {
	return a.blue.SendCommand("REFRESH")
}
