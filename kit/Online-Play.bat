@echo off
rem Online play over Tailscale: double-click this each time you play, and keep the window open.
title Blue Archive Co-op 360 - online play
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Online-Play.ps1"
