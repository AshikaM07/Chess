import EngineCheck from "./EngineCheck";

// Placeholder until the play page (Weeks 3-5): shows that the page is
// cross-origin isolated and that the engine loads.
export default function Home() {
    return (
        <main style={{ padding: 16 }}>
            <h1>Ply</h1>
            <EngineCheck />
        </main>
    );
}
