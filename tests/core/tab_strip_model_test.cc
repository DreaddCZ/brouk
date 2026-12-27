#include "core/tab_strip_model.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace brouk {
namespace {

const ProfileId kMain = "default";
const ProfileId kWork = "p-work";
const ProfileId kHome = "p-home";

std::vector<TabId> Order(const TabStripModel& model) {
  std::vector<TabId> ids;
  for (std::size_t i = 0; i < model.count(); ++i) {
    ids.push_back(model.id_at(i));
  }
  return ids;
}

TEST(TabStripModelTest, AppendActivates) {
  TabStripModel model(kMain);
  EXPECT_FALSE(model.active_id());
  model.AppendTab(1, true);
  model.AppendTab(2, true);
  model.AppendTab(3, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 2, 3}));
  EXPECT_EQ(model.active_id(), 2);
}

TEST(TabStripModelTest, FirstTabIsActiveEvenInBackground) {
  TabStripModel model(kMain);
  model.AppendTab(1, false);
  EXPECT_EQ(model.active_id(), 1);
}

TEST(TabStripModelTest, OpenedTabsGoAfterOpenerInOrder) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, false);
  model.InsertFromOpener(10, 1, false);
  model.InsertFromOpener(11, 1, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 10, 11, 2}));
  EXPECT_EQ(model.active_id(), 1);
  EXPECT_EQ(model.OpenerOf(10), 1);
}

// A link routed to another profile (010) keeps its opener, but the next tab
// from that opener still belongs in the opener's own group.
TEST(TabStripModelTest, InsertFromOpenerStaysInTheOpenersGroup) {
  TabStripModel model(kMain);
  model.AppendTab(2, kWork, true);
  model.AppendFromOpener(3, 2, true);
  model.InsertFromOpener(4, 2, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 4, 3}));
  EXPECT_EQ(*model.ProfileOf(4), kWork);
}

TEST(TabStripModelTest, InsertBeforeActiveKeepsActiveTab) {
  TabStripModel model(kMain);
  model.AppendTab(1, false);
  model.AppendTab(2, true);
  model.InsertFromOpener(10, 1, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 10, 2}));
  EXPECT_EQ(model.active_id(), 2);
}

TEST(TabStripModelTest, UnknownOpenerAppends) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.InsertFromOpener(2, 99, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 2}));
  EXPECT_EQ(model.active_id(), 2);
}

TEST(TabStripModelTest, ClosingOpenedTabReturnsToOpener) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, false);
  model.InsertFromOpener(10, 1, true);
  ASSERT_EQ(model.active_id(), 10);
  model.RemoveTab(10);
  EXPECT_EQ(model.active_id(), 1);
}

TEST(TabStripModelTest, AppendedFromOpenerGoesLastAndReturnsToOpener) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, true);
  model.AppendTab(3, false);
  model.ActivateTab(1);
  model.AppendFromOpener(10, 1, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 2, 3, 10}));
  EXPECT_EQ(*model.ProfileOf(10), kMain);
  model.RemoveTab(10);
  EXPECT_EQ(model.active_id(), 1);
  // Unknown opener: appended without one.
  model.AppendFromOpener(11, 99, true);
  EXPECT_EQ(model.OpenerOf(11), std::nullopt);
}

TEST(TabStripModelTest, ClosingOpenedTabPrefersSibling) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.InsertFromOpener(10, 1, false);
  model.InsertFromOpener(11, 1, true);
  ASSERT_EQ(Order(model), (std::vector<TabId>{1, 10, 11}));
  model.RemoveTab(11);
  EXPECT_EQ(model.active_id(), 10);
}

TEST(TabStripModelTest, ClosingActiveTabSelectsRightThenLeft) {
  TabStripModel model(kMain);
  model.AppendTab(1, false);
  model.AppendTab(2, true);
  model.AppendTab(3, false);
  model.RemoveTab(2);
  EXPECT_EQ(model.active_id(), 3);
  model.RemoveTab(3);
  EXPECT_EQ(model.active_id(), 1);
  model.RemoveTab(1);
  EXPECT_FALSE(model.active_id());
  EXPECT_TRUE(model.empty());
}

TEST(TabStripModelTest, ClosingInactiveTabKeepsActive) {
  TabStripModel model(kMain);
  model.AppendTab(1, false);
  model.AppendTab(2, false);
  model.AppendTab(3, true);
  model.RemoveTab(1);
  EXPECT_EQ(model.active_id(), 3);
  EXPECT_EQ(model.active_index(), 1u);
  EXPECT_FALSE(model.RemoveTab(42));
}

TEST(TabStripModelTest, UserActivationForgetsOpeners) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, false);
  model.InsertFromOpener(10, 1, true);
  model.ActivateTab(2);
  model.ActivateTab(10);
  model.RemoveTab(10);
  // Opener forgotten: falls back to the tab on the right.
  EXPECT_EQ(model.active_id(), 2);
}

TEST(TabStripModelTest, ClosingOpenerClearsChildren) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.InsertFromOpener(10, 1, false);
  model.RemoveTab(1);
  EXPECT_FALSE(model.OpenerOf(10).has_value());
  EXPECT_EQ(model.active_id(), 10);
}

TEST(TabStripModelTest, NextPreviousWrap) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, false);
  model.AppendTab(3, false);
  model.ActivatePrevious();
  EXPECT_EQ(model.active_id(), 3);
  model.ActivateNext();
  EXPECT_EQ(model.active_id(), 1);
  model.ActivateNext();
  EXPECT_EQ(model.active_id(), 2);
}

TEST(TabStripModelTest, ShortcutNumbers) {
  TabStripModel model(kMain);
  for (TabId id = 1; id <= 10; ++id) {
    model.AppendTab(id, false);
  }
  model.ActivateByShortcutNumber(3);
  EXPECT_EQ(model.active_id(), 3);
  model.ActivateByShortcutNumber(9);
  EXPECT_EQ(model.active_id(), 10);
  model.ActivateByShortcutNumber(0);
  EXPECT_EQ(model.active_id(), 10);

  TabStripModel small(kMain);
  small.AppendTab(1, true);
  small.AppendTab(2, false);
  small.ActivateByShortcutNumber(5);
  EXPECT_EQ(small.active_id(), 1);
}

TEST(TabStripModelTest, MoveKeepsActiveTab) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, false);
  model.AppendTab(3, false);
  model.MoveTab(1, 2);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 3, 1}));
  EXPECT_EQ(model.active_id(), 1);
  model.MoveTab(3, 100);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 1, 3}));
  EXPECT_EQ(model.active_id(), 1);
  EXPECT_FALSE(model.MoveTab(42, 0));
}

// Profile groups (003, 005).

std::string Groups(const TabStripModel& model) {
  std::string text;
  for (const TabStripModel::Group& g : model.groups()) {
    text += g.profile + ":" + std::to_string(g.start) + "+" +
            std::to_string(g.count) + (g.collapsed ? "c" : "") + " ";
  }
  return text;
}

TEST(TabStripModelGroupsTest, DefaultGroupAlwaysExistsAndIsLast) {
  TabStripModel model(kMain);
  EXPECT_EQ(Groups(model), "default:0+0 ");
  model.AppendTab(1, kWork, true);
  EXPECT_EQ(Groups(model), "p-work:0+1 default:1+0 ");
  model.AppendTab(2, true);
  model.AppendTab(3, kHome, true);
  model.AppendTab(4, kWork, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 4, 3, 2}));
  EXPECT_EQ(Groups(model), "p-work:0+2 p-home:2+1 default:3+1 ");
  EXPECT_EQ(*model.ProfileOf(3), kHome);
}

TEST(TabStripModelGroupsTest, GroupDisappearsWithItsLastTab) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, true);
  model.RemoveTab(1);
  EXPECT_EQ(Groups(model), "default:0+1 ");
  model.RemoveTab(2);
  EXPECT_EQ(Groups(model), "default:0+0 ");
  // A group that comes back is added again (before the default group).
  model.AppendTab(3, true);
  model.AppendTab(4, kWork, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{4, 3}));
}

TEST(TabStripModelGroupsTest, OpenedTabsStayInTheOpenersProfile) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, true);
  model.InsertFromOpener(10, 1, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 10, 2}));
  EXPECT_EQ(*model.ProfileOf(10), kWork);
  EXPECT_EQ(Groups(model), "p-work:0+2 default:2+1 ");
}

TEST(TabStripModelGroupsTest, MovesStayInsideTheGroup) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, true);
  model.AppendTab(3, true);
  model.AppendTab(4, true);
  model.MoveTab(4, 0);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 2, 4, 3}));
  model.MoveTab(1, 99);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 1, 4, 3}));
}

TEST(TabStripModelGroupsTest, CollapsingTheActiveGroupActivatesAnotherTab) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, true);
  model.AppendTab(3, true);
  EXPECT_TRUE(model.SetGroupCollapsed(kMain, true));
  EXPECT_EQ(model.active_id(), 2);  // The nearest one, to the left.
  EXPECT_EQ(Groups(model), "p-work:0+2 default:2+1c ");
  // Nothing outside the work group is visible now: it stays expanded.
  EXPECT_FALSE(model.SetGroupCollapsed(kWork, true));
  // Activating a tab expands its group.
  model.ActivateTab(3);
  EXPECT_EQ(Groups(model), "p-work:0+2 default:2+1 ");
  EXPECT_TRUE(model.SetGroupCollapsed(kWork, true));
  EXPECT_EQ(model.active_id(), 3);
  EXPECT_FALSE(model.SetGroupCollapsed(kHome, true));  // No such group.
}

TEST(TabStripModelGroupsTest, SwitchingTabsSkipsCollapsedGroups) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kHome, true);
  model.AppendTab(3, true);
  model.SetGroupCollapsed(kHome, true);
  model.ActivateTab(1);
  model.ActivateNext();
  EXPECT_EQ(model.active_id(), 3);
  model.ActivateNext();
  EXPECT_EQ(model.active_id(), 1);
  model.ActivatePrevious();
  EXPECT_EQ(model.active_id(), 3);
}

TEST(TabStripModelGroupsTest, ClosingPrefersVisibleTabs) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kHome, true);
  model.AppendTab(3, kHome, true);
  model.AppendTab(4, true);
  model.SetGroupCollapsed(kHome, true);
  model.ActivateTab(1);
  model.RemoveTab(1);  // Right of it is the collapsed home group.
  EXPECT_EQ(model.active_id(), 4);
  EXPECT_EQ(Groups(model), "p-home:0+2c default:2+1 ");
  model.RemoveTab(4);  // Only collapsed tabs are left: one is shown.
  EXPECT_EQ(model.active_id(), 3);  // The nearest, to the left.
  EXPECT_EQ(Groups(model), "p-home:0+2 default:2+0 ");
}

TEST(TabStripModelGroupsTest, ChangingTheDefaultProfileMovesGroups) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kHome, true);
  model.AppendTab(3, true);
  model.SetDefaultProfile(kWork);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 3, 1}));
  EXPECT_EQ(Groups(model), "p-home:0+1 default:1+1 p-work:2+1 ");
  EXPECT_EQ(model.active_id(), 3);
  model.AppendTab(4, false);  // New tabs go to the new default profile.
  EXPECT_EQ(*model.ProfileOf(4), kWork);
}

TEST(TabStripModelPinnedTest, PinnedTabsGoToTheStartOfTheirGroup) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, true);
  model.AppendTab(3, kWork, true);
  model.AppendTab(4, true);
  model.AppendTab(5, true);
  EXPECT_TRUE(model.SetPinned(3, true));
  EXPECT_TRUE(model.SetPinned(5, true));
  EXPECT_FALSE(model.SetPinned(5, true));  // Already pinned.
  EXPECT_EQ(Order(model), (std::vector<TabId>{3, 1, 2, 5, 4}));
  EXPECT_TRUE(model.IsPinned(3));
  EXPECT_FALSE(model.IsPinned(1));
  std::vector<TabStripModel::Group> groups = model.groups();
  EXPECT_EQ(groups[0].pinned_count, 1U);
  EXPECT_EQ(groups[1].pinned_count, 1U);
  EXPECT_EQ(groups[1].start, 3U);
  // A second pinned tab goes after the first one.
  model.SetPinned(2, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{3, 2, 1, 5, 4}));
  EXPECT_EQ(model.active_id(), 5);  // Still the same tab.
}

TEST(TabStripModelPinnedTest, UnpinnedTabGoesRightAfterThePinnedOnes) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, true);
  model.AppendTab(3, true);
  model.SetPinned(2, true);
  model.SetPinned(3, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 3, 1}));
  EXPECT_TRUE(model.SetPinned(2, false));
  EXPECT_EQ(Order(model), (std::vector<TabId>{3, 2, 1}));
  EXPECT_EQ(model.groups()[0].pinned_count, 1U);
  EXPECT_EQ(model.active_id(), 3);
}

TEST(TabStripModelPinnedTest, MovesKeepPinnedAndOtherTabsApart) {
  TabStripModel model(kMain);
  for (TabId id = 1; id <= 4; ++id) {
    model.AppendTab(id, true);
  }
  model.SetPinned(1, true);
  model.SetPinned(2, true);
  model.MoveTab(4, 0);  // Not before the pinned tabs.
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 2, 4, 3}));
  model.MoveTab(1, 99);  // Not after them either.
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 1, 4, 3}));
}

TEST(TabStripModelPinnedTest, LinksFromAPinnedTabOpenAfterThePinnedTabs) {
  TabStripModel model(kMain);
  model.AppendTab(1, true);
  model.AppendTab(2, true);
  model.AppendTab(3, true);
  model.SetPinned(1, true);
  model.SetPinned(2, true);
  model.ActivateTab(1);
  model.InsertFromOpener(10, 1, false);
  model.InsertFromOpener(11, 1, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 2, 10, 11, 3}));
  EXPECT_FALSE(model.IsPinned(10));
}

TEST(TabStripModelPinnedTest, LastActiveTabOfAGroup) {
  TabStripModel model(kMain);
  EXPECT_FALSE(model.LastActiveTabOf(kWork));
  model.AppendTab(1, kWork, false);
  model.AppendTab(2, kWork, false);
  EXPECT_EQ(model.LastActiveTabOf(kWork), 1);  // The first tab was active.
  model.AppendTab(3, true);
  model.ActivateTab(2);
  model.ActivateTab(3);
  EXPECT_EQ(model.LastActiveTabOf(kWork), 2);
  model.RemoveTab(2);
  EXPECT_EQ(model.LastActiveTabOf(kWork), 1);
}

TEST(TabStripModelPinnedTest, CloseOthersAndSidesStayInTheGroupAndKeepPinned) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  for (TabId id = 2; id <= 6; ++id) {
    model.AppendTab(id, true);
  }
  model.SetPinned(2, true);
  // Default group: 2 (pinned), 3, 4, 5, 6.
  using Scope = TabStripModel::CloseScope;
  EXPECT_EQ(model.TabsToClose(4, Scope::kOthers),
            (std::vector<TabId>{3, 5, 6}));
  EXPECT_EQ(model.TabsToClose(4, Scope::kRight), (std::vector<TabId>{5, 6}));
  EXPECT_EQ(model.TabsToClose(4, Scope::kLeft), (std::vector<TabId>{3}));
  EXPECT_EQ(model.TabsToClose(2, Scope::kOthers),
            (std::vector<TabId>{3, 4, 5, 6}));
  EXPECT_TRUE(model.TabsToClose(1, Scope::kOthers).empty());  // Alone.
  EXPECT_TRUE(model.TabsToClose(99, Scope::kOthers).empty());
}

TEST(TabStripModelPinnedTest, InsertAfterGoesNextToTheTabInItsGroup) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, true);
  model.AppendTab(3, true);
  model.InsertAfter(10, 1, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 10, 2, 3}));
  EXPECT_EQ(*model.ProfileOf(10), kWork);
  EXPECT_EQ(model.active_id(), 10);
  EXPECT_FALSE(model.OpenerOf(10));
  // After a pinned tab: after all the pinned tabs.
  model.SetPinned(2, true);
  model.SetPinned(1, true);
  model.InsertAfter(11, 2, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 1, 11, 10, 3}));
}

TEST(TabStripModelPinnedTest, InsertInGroupAtAPosition) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, true);
  model.AppendTab(3, true);
  model.SetPinned(1, true);
  // Work group: 1 (pinned), 2. Position 1 is right after the pinned tab.
  model.InsertInGroup(10, kWork, 1, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 10, 2, 3}));
  // Never among the pinned tabs, and clamped to the group's end.
  model.InsertInGroup(11, kWork, 0, false);
  model.InsertInGroup(12, kWork, 99, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 11, 10, 2, 12, 3}));
  EXPECT_EQ(model.active_id(), 12);
  // A profile without a group gets one.
  model.InsertInGroup(13, kHome, 5, false);
  EXPECT_EQ(*model.ProfileOf(13), kHome);
  EXPECT_EQ(model.groups().size(), 3U);
}

std::vector<ProfileId> GroupOrder(const TabStripModel& model) {
  std::vector<ProfileId> profiles;
  for (const TabStripModel::Group& group : model.groups()) {
    profiles.push_back(group.profile);
  }
  return profiles;
}

TEST(TabStripModelDragTest, MoveGroupMovesAllItsTabsAndKeepsDefaultLast) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, false);
  model.AppendTab(3, kHome, false);
  model.AppendTab(4, false);
  model.SetPinned(2, true);
  model.SetGroupCollapsed(kHome, true);
  EXPECT_TRUE(model.MoveGroup(kHome, 0));
  EXPECT_EQ(GroupOrder(model), (std::vector<ProfileId>{kHome, kWork, kMain}));
  EXPECT_EQ(Order(model), (std::vector<TabId>{3, 2, 1, 4}));
  EXPECT_TRUE(model.IsPinned(2));
  EXPECT_TRUE(model.groups()[0].collapsed);
  EXPECT_EQ(model.active_id(), 1);
  // Never after the default profile's group, which itself does not move.
  EXPECT_TRUE(model.MoveGroup(kHome, 99));
  EXPECT_EQ(GroupOrder(model), (std::vector<ProfileId>{kWork, kHome, kMain}));
  EXPECT_FALSE(model.MoveGroup(kHome, 5));
  EXPECT_FALSE(model.MoveGroup(kMain, 0));
  EXPECT_FALSE(model.MoveGroup("p-none", 0));
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 1, 3, 4}));
}

TEST(TabStripModelDragTest, MovedGroupKeepsItsOrderWhenTabsAreAdded) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kHome, false);
  model.MoveGroup(kHome, 0);
  model.AppendTab(3, kWork, false);
  model.AppendTab(4, kHome, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{2, 4, 1, 3}));
}

TEST(TabStripModelDragTest, MovedTabKeepsPinnedAndGoesWhereDropped) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, kWork, false);
  model.AppendTab(3, kWork, false);
  model.SetPinned(1, true);
  // Work: 1 (pinned), 2, 3. An unpinned tab never goes among pinned ones.
  model.InsertMovedTab(10, kWork, 0, false, 0, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 10, 2, 3}));
  // A pinned tab stays among the pinned ones.
  model.InsertMovedTab(11, kWork, 9, true, 0, false);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 11, 10, 2, 3}));
  EXPECT_TRUE(model.IsPinned(11));
  model.InsertMovedTab(12, kWork, 3, false, 0, true);
  EXPECT_EQ(Order(model), (std::vector<TabId>{1, 11, 10, 12, 2, 3}));
  EXPECT_EQ(model.active_id(), 12);
}

TEST(TabStripModelDragTest, MovedTabCreatesItsGroupWhereDropped) {
  TabStripModel model(kMain);
  model.AppendTab(1, kWork, true);
  model.AppendTab(2, true);
  model.InsertMovedTab(3, kHome, 0, false, 0, false);
  EXPECT_EQ(GroupOrder(model), (std::vector<ProfileId>{kHome, kWork, kMain}));
  // A group index past the end still places it before the default group.
  TabStripModel other(kMain);
  other.AppendTab(1, true);
  other.InsertMovedTab(2, kWork, 0, false, 7, true);
  EXPECT_EQ(GroupOrder(other), (std::vector<ProfileId>{kWork, kMain}));
  EXPECT_EQ(Order(other), (std::vector<TabId>{2, 1}));
  // Into the default profile's group, which always exists.
  other.InsertMovedTab(3, kMain, 0, false, 0, false);
  EXPECT_EQ(Order(other), (std::vector<TabId>{2, 3, 1}));
}

TEST(TabStripModelDragTest, MovedTabIntoAnEmptyWindow) {
  TabStripModel model(kMain);
  model.InsertMovedTab(1, kWork, 0, true, 0, false);
  EXPECT_EQ(model.active_id(), 1);
  EXPECT_TRUE(model.IsPinned(1));
  EXPECT_EQ(GroupOrder(model), (std::vector<ProfileId>{kWork, kMain}));
}

}  // namespace
}  // namespace brouk
