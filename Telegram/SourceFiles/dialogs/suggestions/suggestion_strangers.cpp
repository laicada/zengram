/*
This file is part of Zengram, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "dialogs/suggestions/suggestion.h"
#include "dialogs/ui/dialogs_top_bar_suggestion_content.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/text/text_utilities.h"
#include "window/window_session_controller.h"
#include "zengram/zengram_settings.h"
#include "zengram/zengram_strangers.h"
#include "zengram/zengram_strangers_box.h"

namespace Dialogs::TopBarSuggestions {
namespace {

bool Available(const Context &context) {
	return Zengram::UnseenStrangers(context.session) > 0;
}

void Activate(ActivateArgs args) {
	const auto session = args.context.session;
	const auto content = args.context.ensureContent();
	const auto controller = args.context.findController();
	const auto recompute = args.recompute;

	content->setRightIcon(TopBarSuggestionContent::RightIcon::Close);
	content->setHideCallback([=] {
		Zengram::MarkStrangersSeen(session);
	});
	content->setClickedCallback([=] {
		Zengram::ShowStrangersBox(controller);
	});
	content->setLeadingWidget(nullptr);
	rpl::single(rpl::empty) | rpl::then(
		Zengram::StrangersChanges(session)
	) | rpl::map([=] {
		return Zengram::UnseenStrangers(session);
	}) | rpl::distinct_until_changed(
	) | rpl::on_next([=](int count) {
		if (!count) {
			recompute();
			return;
		}
		content->setContent(
			tr::bold(Zengram::Tr("Lightning rod", "Громоотвод")),
			{ Zengram::Tr(
				"New from strangers: %1",
				"Новое от незнакомцев: %1").arg(count) });
	}, *args.lifetime);
	args.done(content, [content] { content->prepareCollapseSnapshot(); });
}

} // namespace

Spec MakeStrangersSpec() {
	return {
		.priority = Priority::Strangers,
		.available = Available,
		.activate = Activate,
	};
}

} // namespace Dialogs::TopBarSuggestions
