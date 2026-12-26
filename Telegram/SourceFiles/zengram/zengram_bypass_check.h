/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Main {
class Account;
} // namespace Main

namespace Ui {
class GenericBox;
} // namespace Ui

namespace Zengram {

// "Check the bypass": tries every way to every Telegram data center and says
// in plain words what works. The details are copied as one line, without
// anything about the user or the address of the computer.
void BypassCheckBox(
	not_null<Ui::GenericBox*> box,
	not_null<Main::Account*> account);

} // namespace Zengram
