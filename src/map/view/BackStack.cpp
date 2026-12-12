#include "map/view/BackStack.h"

namespace fo76mm::view {
    BackTarget NextBack(const BackState& s) {
        if (s.travel) return BackTarget::Travel;
        if (s.photoGallery) return BackTarget::PhotoGallery;
        if (s.missions) return BackTarget::Missions;
        if (s.questPreview) return BackTarget::QuestPreview;
        if (s.nukeTargeting && s.nukeCandidate) return BackTarget::NukeCandidate;
        if (s.searchResults) return BackTarget::SearchResults;
        if (s.pinEditor) return BackTarget::PinEditor;
        if (s.pinList) return BackTarget::PinList;
        if (s.contextMenu) return BackTarget::ContextMenu;
        if (s.locationList) return BackTarget::LocationList;
        if (s.options) return BackTarget::Options;
        if (s.card) return s.cardExpanded ? BackTarget::CardCollapse : BackTarget::Card;
        if (s.activityPanel) return BackTarget::ActivityPanel;
        return s.nukeTargeting ? BackTarget::NukeCancel : BackTarget::CloseMap;
    }
}
