pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: root
    width: 600
    height: 300
    EchoArtistLinks {
        id: links
        x: 20
        y: 30
        width: 240
        artists: [
            {
                name: "Benjamin",
                id: "177130"
            },
            {
                name: "澤野弘之",
                id: "819321"
            },
            {
                name: "mpi",
                id: "170949"
            }
        ]
    }
    SignalSpy {
        id: picked
        target: links
        signalName: "artistRequested"
    }
    TestCase {
        name: "ArtistLinks"
        when: windowShown
        function init() {
            root.Window.window.height = 300;
            root.height = 300;
            links.visible = true;
            links.scale = 1;
            links.resourceActive = true;
            links.requireCompleteName = false;
            links.width = 240;
            links.artists = [
                {
                    name: "Benjamin",
                    id: "177130"
                },
                {
                    name: "澤野弘之",
                    id: "819321"
                },
                {
                    name: "mpi",
                    id: "170949"
                }
            ];
            picked.clear();
        }
        function test_firstNameSurvivesColdRowReuse() {
            links.artists = [
                {
                    name: "First",
                    id: "11"
                }
            ];
            const first = findChild(links, "artistLink-0");
            verify(first !== null);
            for (let i = 0; i < 10; ++i) {
                links.artists = [];
                compare(links.visibleCount, 0);
                verify(!first.visible);
                verify(!first.enabled);
                links.artists = [
                    {
                        name: "Next " + i,
                        id: String(100 + i)
                    }
                ];
                compare(findChild(links, "artistLink-0"), first);
                verify(first.visible);
                compare(first.text, "Next " + i);
                picked.clear();
                mouseClick(first);
                compare(picked.count, 1);
                compare(picked.signalArguments[0][0], String(100 + i));
            }
            links.width = 500;
            links.artists = [
                {
                    name: "One",
                    id: "1"
                },
                {
                    name: "Two",
                    id: "2"
                }
            ];
            compare(links.visibleCount, 2);
            compare(findChild(links, "artistLink-0"), first);
            links.artists = [];
            compare(findChild(links, "artistLink-0"), first);
            verify(!first.visible);
        }
        function test_fullNamesCollapseAndMenuRetires() {
            compare(findChild(links, "artistOverflowMenu"), null);
            links.width = 110;
            tryVerify(() => links.hiddenCount > 0);
            compare(links.visibleCount, 1);
            compare(findChild(links, "artistLink-0").width, findChild(links, "artistLink-0").implicitWidth);
            compare(findChild(links, "artistLink-1"), null);
            const button = findChild(links, "artistOverflowButton");
            compare(button.text, "+2");
            button.forceActiveFocus();
            keyClick(Qt.Key_Space);
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            let menu = findChild(links, "artistOverflowMenu");
            tryCompare(menu, "opened", true);
            const artist = findChild(menu, "artistOverflowEntry-1");
            verify(artist !== null);
            compare(artist.text, "澤野弘之");
            artist.forceActiveFocus();
            keyClick(Qt.Key_Space);
            tryCompare(picked, "count", 1);
            compare(picked.signalArguments[0][0], "819321");
            tryCompare(menu, "visible", false);
            menu = null;
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
            mouseClick(button);
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            links.resourceActive = false;
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
        }
        function test_longSingleAndBandIdentity() {
            links.width = 80;
            links.artists = [
                {
                    name: "Simon & Garfunkel",
                    id: "33351"
                }
            ];
            tryCompare(links, "visibleCount", 1);
            compare(links.hiddenCount, 0);
            verify(links.truncated);
            const artist = findChild(links, "artistLink-0");
            compare(artist.text, "Simon & Garfunkel");
            verify(artist.width < artist.implicitWidth);
            mouseClick(artist);
            compare(picked.signalArguments[0][0], "33351");
            links.requireCompleteName = true;
            compare(artist.enabled, false);
        }
        function test_fullNamesInDetailsStillNavigateAndMissingIdDoesNot() {
            links.width = 110;
            links.requireCompleteName = true;
            compare(links.visibleCount, 1);
            const first = findChild(links, "artistLink-0");
            verify(first.enabled);
            mouseClick(first);
            compare(picked.signalArguments[0][0], "177130");
            links.artists = [
                {
                    name: "Very long unknown name",
                    id: ""
                },
                {
                    name: "Another unknown",
                    id: "0"
                }
            ];
            const button = findChild(links, "artistOverflowButton");
            mouseClick(button);
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            const menu = findChild(links, "artistOverflowMenu");
            tryCompare(menu, "opened", true);
            compare(findChild(menu, "artistOverflowEntry-0").enabled, false);
            compare(findChild(menu, "artistOverflowEntry-1").enabled, false);
            keyClick(Qt.Key_Escape);
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
        }
        function test_longListHasBoundedHeightAndKeepsLastArtist_data() {
            return [
                {
                    tag: "100",
                    scale: 1
                },
                {
                    tag: "125",
                    scale: 1.25
                }
            ];
        }
        function test_longListHasBoundedHeightAndKeepsLastArtist(data) {
            root.Window.window.height = 800;
            root.height = 800;
            links.scale = data.scale;
            links.width = 80;
            const artists = [];
            for (let i = 0; i < 23; ++i)
                artists.push({
                    name: "参与歌手 " + (i + 1),
                    id: String(1000 + i)
                });
            links.artists = artists;
            verify(waitForRendering(links));
            const button = findChild(links, "artistOverflowButton");
            button.forceActiveFocus();
            keyClick(Qt.Key_Space);
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            const menu = findChild(links, "artistOverflowMenu");
            tryCompare(menu, "opened", true);
            verify(menu.height <= 320 * data.scale + 0.01);
            verify(menu.height >= 300 * data.scale);
            const view = menu.contentItem;
            tryVerify(() => view.contentHeight > view.height);
            verify(view.interactive);
            menu.currentIndex = 22;
            tryCompare(view, "currentIndex", 22);
            tryVerify(() => view.contentY > 0);
            verify(waitForRendering(links));
            const last = findChild(menu, "artistOverflowEntry-22");
            verify(last !== null);
            compare(last.text, "参与歌手 23");
            last.forceActiveFocus();
            keyClick(Qt.Key_Space);
            tryCompare(picked, "count", 1);
            compare(picked.signalArguments[0][0], "1022");
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
        }
        function test_intrinsicWidthDoesNotDependOnAllocation() {
            links.width = Qt.binding(() => links.implicitWidth);
            tryVerify(() => links.width > 100);
            compare(links.hiddenCount, 0);
            compare(links.visibleCount, links.artists.length);
            compare(links.truncated, false);
        }
        function test_inheritedScaleAppliesToMenu() {
            links.width = 100;
            links.scale = 1.25;
            verify(waitForRendering(links));
            mouseClick(findChild(links, "artistOverflowButton"));
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            const menu = findChild(links, "artistOverflowMenu");
            tryCompare(menu, "opened", true);
            compare(menu.uiScale, 1.25);
            compare(findChild(menu, "artistOverflowEntry-1").uiScale, 1.25);
            keyClick(Qt.Key_Escape);
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
        }
        function test_resizeAndSourceChange() {
            links.width = 30;
            compare(links.visibleCount, 1);
            compare(links.hiddenCount, 2);
            verify(findChild(links, "artistLink-0").width > 0);
            compare(findChild(links, "artistOverflowButton").visible, false);
            links.width = 500;
            compare(links.visibleCount, 3);
            compare(links.hiddenCount, 0);
            links.width = 100;
            verify(waitForRendering(links));
            mouseClick(findChild(links, "artistOverflowButton"));
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            links.artists = [
                {
                    name: "Next artist",
                    id: "25"
                }
            ];
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
        }
        function test_longFirstArtistKeepsCounterContext_data() {
            return [
                {
                    tag: "latin",
                    name: "Simon & Garfunkel"
                },
                {
                    tag: "cjk",
                    name: "非常长的首位歌手姓名"
                }
            ];
        }
        function test_longFirstArtistKeepsCounterContext(data) {
            links.width = 85;
            links.textObjectName = "firstArtistText";
            links.artists = [
                {
                    id: "33351",
                    name: data.name
                },
                {
                    id: "819321",
                    name: "澤野弘之"
                }
            ];
            verify(waitForRendering(links));
            compare(links.visibleCount, 1);
            compare(links.hiddenCount, 1);
            const first = findChild(links, "artistLink-0");
            const label = findChild(links, "firstArtistText");
            const counter = findChild(links, "artistOverflowButton");
            verify(first.width < first.implicitWidth);
            verify(label.text.startsWith(data.name[0]));
            verify(label.text.endsWith("…"));
            verify(counter.visible);
            compare(counter.text, "+1");
            verify(counter.x >= first.width);
            verify(counter.x + counter.width <= links.width);
            mouseClick(first);
            compare(picked.signalArguments[0][0], "33351");
            counter.forceActiveFocus();
            keyClick(Qt.Key_Space);
            tryVerify(() => findChild(links, "artistOverflowMenu") !== null);
            const menu = findChild(links, "artistOverflowMenu");
            tryCompare(menu, "opened", true);
            compare(findChild(menu, "artistOverflowEntry-0").text, data.name);
            const second = findChild(menu, "artistOverflowEntry-1");
            second.forceActiveFocus();
            keyClick(Qt.Key_Space);
            tryCompare(picked, "count", 2);
            compare(picked.signalArguments[1][0], "819321");
            tryVerify(() => findChild(links, "artistOverflowMenu") === null);
        }
        function test_highlightEscapesAndClipsServerRanges() {
            const ranges = [
                {
                    start: 1,
                    length: 2
                }
            ];
            compare(EchoTextPresentation.highlighted("A中文…", "A中文长文", ranges, "#0071e3"), 'A<font color="#0071e3">中文</font>…');
            compare(EchoTextPresentation.highlighted("<img>&", "<img>&", [], "#0071e3"), "&lt;img&gt;&amp;");
        }
    }
}
