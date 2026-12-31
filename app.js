document.addEventListener("DOMContentLoaded", () => {
  const navToggle = document.getElementById("navToggle");
  const navLinks = document.getElementById("navLinks");

  if (navToggle && navLinks) {
    navToggle.addEventListener("click", () => {
      navLinks.classList.toggle("open");
    });
    navLinks.querySelectorAll("a").forEach((link) => {
      link.addEventListener("click", () => navLinks.classList.remove("open"));
    });
  }

  // Interactive reference tabs
  const tabButtons = document.querySelectorAll(".tab-btn");
  const tabPanels = document.querySelectorAll(".tab-panel");
  tabButtons.forEach((btn) => {
    btn.addEventListener("click", () => {
      const targetId = btn.getAttribute("data-tab");
      tabButtons.forEach((b) => b.classList.remove("active"));
      tabPanels.forEach((p) => p.classList.remove("active"));
      btn.classList.add("active");
      const target = document.getElementById(targetId);
      if (target) target.classList.add("active");
    });
  });

  // Live pinout filter
  const pinSearch = document.getElementById("pinSearch");
  const pinTable = document.getElementById("pinTable");
  if (pinSearch && pinTable) {
    const rows = Array.from(pinTable.querySelectorAll("tbody tr"));
    pinSearch.addEventListener("input", () => {
      const q = pinSearch.value.trim().toLowerCase();
      rows.forEach((row) => {
        const match = row.textContent.toLowerCase().includes(q);
        row.style.display = match ? "" : "none";
      });
    });
  }
});
