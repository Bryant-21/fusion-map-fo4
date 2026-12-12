#pragma once

namespace fo76mm::view {
    enum class BackTarget {
        Travel,
        PhotoGallery,
        Missions,
        QuestPreview,
        NukeCandidate,
        SearchResults,
        PinEditor,
        PinList,
        ContextMenu,
        LocationList,
        Options,
        CardCollapse,
        Card,
        ActivityPanel,
        NukeCancel,
        CloseMap
    };

    struct BackState {
        bool travel, photoGallery, missions, questPreview, nukeCandidate, searchResults, pinEditor, pinList,
            contextMenu, locationList, options, card, cardExpanded, activityPanel, nukeTargeting;
    };

    BackTarget NextBack(const BackState& s);
}
